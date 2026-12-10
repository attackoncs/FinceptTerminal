#include "ui/navigation/ToolBar.h"

#include "auth/AuthManager.h"
#include "services/agent_tasks/TaskRunService.h"
#include "services/llm/LlmService.h"
#include "services/billing/PlanAccess.h"
#include "ui/pushpins/PushpinBar.h"
#include "ui/theme/Theme.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/EnterprisePromo.h"
#include "ui/widgets/ThemeHelpers.h"
#include "ui/widgets/ThemeIcon.h"
#include "ui/widgets/MnemonicText.h"
#include "ui/widgets/PlanHint.h"

#include <QAction>
#include <QDateTime>
#include <QEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>

namespace fincept::ui {

static QString menu_ss() {
    return QString("QMenuBar{background:transparent;color:%1;border:none;spacing:0;}"
                   "QMenuBar::item{background:transparent;padding:4px 10px;}"
                   "QMenuBar::item:selected{background:%2;color:%3;}")
        .arg(colors::TEXT_SECONDARY())
        .arg(colors::BG_RAISED())
        .arg(colors::TEXT_PRIMARY());
}

static QString popup_ss() {
    return QString("QMenu{background:%1;color:%2;border:1px solid %3;padding:4px 0;}"
                   "QMenu::item{padding:5px 24px 5px 12px;}"
                   "QMenu::item:selected{background:%4;}"
                   "QMenu::item:disabled{color:%5;}"
                   "QMenu::separator{background:%3;height:1px;margin:4px 8px;}")
        .arg(colors::BG_SURFACE())
        .arg(colors::TEXT_PRIMARY())
        .arg(colors::BORDER_MED())
        .arg(colors::BG_RAISED())
        .arg(colors::TEXT_TERTIARY());
}

static QString navigate_popup_ss() {
    return QString("QMenu{background:%1;color:%2;border:1px solid %3;padding:2px 0;}"
                   "QMenu::item{padding:3px 20px 3px 10px;}"
                   "QMenu::item:selected{background:%4;}"
                   "QMenu::item:disabled{color:%5;font-weight:700;padding:6px 10px 2px 10px;}"
                   "QMenu::separator{background:%3;height:1px;margin:2px 6px;}"
                   "QMenu::scroller{background:%1;height:14px;}"
                   "QMenu::scroller:hover{background:%4;}")
        .arg(colors::BG_SURFACE())
        .arg(colors::TEXT_PRIMARY())
        .arg(colors::BORDER_MED())
        .arg(colors::BG_RAISED())
        .arg(colors::AMBER());
}


ToolBar::ToolBar(QWidget* parent) : QWidget(parent) {
    // Heights / widths here are for the default font size; they grow with the
    // user's font (metrics::follow_*, and refresh_theme() for the max widths).
    metrics::follow_fixed_height(this, 32);
    // Fill the whole host toolbar row: apply_responsive_layout() decides what
    // fits in that width (a Preferred policy let QToolBar size this row to its
    // own size hint, which shrinks as items collapse).
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* hl = new QHBoxLayout(this);
    hl->setContentsMargins(4, 0, 6, 0);
    hl->setSpacing(0);

    menu_bar_ = new QMenuBar(this);
    // Keep the menu inline in the toolbar on macOS. Without this, Qt migrates
    // the QMenuBar into the native screen-top application menu, leaving
    // File/Navigate/View/Help missing from the toolbar row on Mac builds.
    menu_bar_->setNativeMenuBar(false);
    menu_bar_->setStyleSheet(menu_ss());
    rebuild_menus();
    hl->addWidget(menu_bar_);

    command_bar_ = new CommandBar(this);
    command_bar_->setMinimumWidth(80);
    command_bar_->setMaximumWidth(280);
    command_bar_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    connect(command_bar_, &CommandBar::navigate_to, this, &ToolBar::navigate_to);
    connect(command_bar_, &CommandBar::dock_command, this, &ToolBar::dock_command);
    connect(command_bar_, &CommandBar::toolbar_action, this, &ToolBar::action_triggered); // menu actions found by search
    hl->addWidget(command_bar_);

    auto sep = [&]() -> QLabel* {
        auto* s = new QLabel("|");
        s->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        hl->addWidget(s);
        separators_.append(s);
        return s;
    };

    auto mk = [](const QString& t) -> QLabel* {
        auto* l = new QLabel(t);
        l->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        return l;
    };

    sep();
    // FINCEPT / TERMINAL are brand marks — set raw, never translated.
    fincept_label_ = mk(QStringLiteral("FINCEPT "));
    hl->addWidget(fincept_label_);
    branding_label_ = mk(QStringLiteral("TERMINAL"));
    hl->addWidget(branding_label_);
    subtitle_label_ = mk({});
    hl->addWidget(subtitle_label_);
    live_gap_ = mk("  ");
    hl->addWidget(live_gap_);
    live_dot_ = mk(QString::fromUtf8("\xe2\x97\x8f")); // U+25CF — pure icon, no translation
    hl->addWidget(live_dot_);
    live_label_ = mk({});
    hl->addWidget(live_label_);

    // AI activity: is the model still working (and on what), or has it finished.
    ai_status_ = mk({});
    ai_status_->setVisible(false);
    hl->addSpacing(6);
    hl->addWidget(ai_status_);
    ai_pulse_timer_ = new QTimer(this);
    ai_pulse_timer_->setInterval(450);
    connect(ai_pulse_timer_, &QTimer::timeout, this, [this]() {
        ai_pulse_on_ = !ai_pulse_on_;
        update_ai_status();
    });
    ai_done_timer_ = new QTimer(this);
    ai_done_timer_->setSingleShot(true);
    ai_done_timer_->setInterval(6000);
    connect(ai_done_timer_, &QTimer::timeout, this, [this]() {
        ai_finished_ = false;
        update_ai_status();
    });
    {
        auto& llm = ai_chat::LlmService::instance();
        ai_running_ = llm.active_requests();
        ai_step_ = llm.activity_text();
        connect(&llm, &ai_chat::LlmService::activity_changed, this, [this](int running, const QString& what) {
            const bool was_running = ai_running_ > 0;
            ai_running_ = running;
            ai_step_ = what;
            if (running > 0) {
                ai_finished_ = false;
                ai_done_timer_->stop();
                if (!ai_pulse_timer_->isActive()) {
                    ai_pulse_on_ = true;
                    ai_pulse_timer_->start();
                }
            } else {
                ai_pulse_timer_->stop();
                if (was_running) {
                    ai_finished_ = true;
                    ai_done_timer_->start();
                }
            }
            update_ai_status();
        });
    }

    sep();

    // Inline pushpin chips — used to live in a separate toolbar row, now
    // embedded directly so symbol pins share the row with menus and clock.
    pushpin_bar_ = new PushpinBar(this);
    pushpin_bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    hl->addWidget(pushpin_bar_, 1);

    sep();

    clock_label_ = mk("");
    clock_label_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    hl->addWidget(clock_label_);

    hl->addStretch(0);
    hl->addSpacing(8); // keeps the clock's seconds from touching the user name

    user_label_ = mk("---");
    user_label_->setMaximumWidth(120);
    hl->addWidget(user_label_);
    sep();
    credits_label_ = mk("---");
    credits_label_->setMaximumWidth(100);
    hl->addWidget(credits_label_);
    sep();
    plan_btn_ = new QPushButton(QStringLiteral("---"));
    metrics::follow_fixed_height(plan_btn_, 20);
    plan_btn_->setCursor(Qt::PointingHandCursor);
    plan_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(plan_btn_, &QPushButton::clicked, this, &ToolBar::plan_clicked);
    hl->addWidget(plan_btn_);
    // The plan badge and the balance explain the plan on hover: what is
    // included, what it saved — from the server's plan table (PlanAccess).
    connect(&fincept::billing::PlanAccess::instance(), &fincept::billing::PlanAccess::changed, this, [this]() {
        if (plan_btn_)
            plan_btn_->setToolTip(plan::badge_tooltip());
        if (credits_label_)
            credits_label_->setToolTip(plan::credits_tooltip());
    });
    hl->addSpacing(4);

    // Enterprise CTA. Deliberately added without its own separator: the
    // credits/chat visibility toggles in apply_responsive_layout() index into
    // separators_ by position, so inserting one here would shift them.
    upgrade_btn_ = new QPushButton;
    metrics::follow_fixed_height(upgrade_btn_, 20);
    upgrade_btn_->setCursor(Qt::PointingHandCursor);
    upgrade_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(upgrade_btn_, &QPushButton::clicked, this, &ToolBar::upgrade_clicked);
    hl->addWidget(upgrade_btn_);
    sep();

    chat_mode_btn_ = new QPushButton;
    metrics::follow_fixed_height(chat_mode_btn_, 20);
    chat_mode_btn_->setCursor(Qt::PointingHandCursor);
    chat_mode_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(chat_mode_btn_, &QPushButton::clicked, this, &ToolBar::chat_mode_toggled);
    hl->addWidget(chat_mode_btn_);
    // Agent run badges (no separator of their own: separators_ is indexed by position).
    chat_runs_badge_ = new QLabel(this);
    chat_attention_badge_ = new QLabel(this);
    for (QLabel* badge : {chat_runs_badge_, chat_attention_badge_}) {
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        badge->setVisible(false);
        hl->addSpacing(3);
        hl->addWidget(badge);
    }
    {
        auto& runs = agent_tasks::TaskRunService::instance();
        chat_active_runs_ = runs.active_count();
        chat_attention_runs_ = runs.attention_count();
        connect(&runs, &agent_tasks::TaskRunService::attention_changed, this, [this](int active, int attention) {
            chat_active_runs_ = active;
            chat_attention_runs_ = attention;
            update_chat_badge();
        });
    }
    sep();

    logout_btn_ = new QPushButton;
    logout_btn_->setProperty("fincept_agent_risk", "account"); // agents: signs out
    metrics::follow_fixed_height(logout_btn_, 20);
    logout_btn_->setCursor(Qt::PointingHandCursor);
    logout_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(logout_btn_, &QPushButton::clicked, this, &ToolBar::logout_clicked);
    hl->addWidget(logout_btn_);

    // Overflow: shown only when apply_responsive_layout() had to collapse an
    // action (or the account info) out of the row; its menu lists those.
    overflow_btn_ = new QToolButton(this);
    overflow_btn_->setIcon(theme_icon(ThemeGlyph::Menu));
    overflow_btn_->setCursor(Qt::PointingHandCursor);
    overflow_btn_->setPopupMode(QToolButton::InstantPopup);
    overflow_btn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    metrics::follow_fixed_height(overflow_btn_, 20);
    auto* overflow_menu = new QMenu(overflow_btn_);
    overflow_btn_->setMenu(overflow_menu);
    connect(overflow_menu, &QMenu::aboutToShow, this, [this, overflow_menu]() { fill_overflow_menu(overflow_menu); });
    overflow_btn_->setVisible(false);
    hl->addSpacing(4);
    hl->addWidget(overflow_btn_);

    retranslateUi();

    clock_timer_ = new QTimer(this);
    clock_timer_->setInterval(1000);
    connect(clock_timer_, &QTimer::timeout, this, &ToolBar::update_clock);
    // Started in showEvent() and stopped in hideEvent() (§P3).
    update_clock();

    connect(&auth::AuthManager::instance(), &auth::AuthManager::auth_state_changed, this,
            &ToolBar::refresh_user_display);
    // The credits chip follows the balance billed responses report (X-Credits-
    // Balance) instead of re-polling /user/profile for it.
    connect(&auth::AuthManager::instance(), &auth::AuthManager::credit_balance_changed, this,
            [this](double) { refresh_user_display(); });

    connect(&ThemeManager::instance(), &ThemeManager::theme_changed, this, [this](const ThemeTokens&) {
        refresh_theme();
        refresh_user_display(); // re-elide the user name for the new width / font
    });
    // Widths follow the font: re-fit the row once the change is fully applied
    // (apply_responsive_layout() does nothing while the handlers run).
    connect(&ThemeManager::instance(), &ThemeManager::appearance_settled, this,
            [this]() { apply_responsive_layout(width()); });

    refresh_theme();
    refresh_user_display();
}

void ToolBar::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) {
        retranslateUi();
    }
    QWidget::changeEvent(e);
}

void ToolBar::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    update_clock(); // catch up immediately after being hidden
    clock_timer_->start();
}

void ToolBar::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    clock_timer_->stop();
}

void ToolBar::retranslateUi() {
    if (subtitle_label_)
        subtitle_label_->setText(tr("  |  PROFESSIONAL RESEARCH DESK"));
    if (live_label_)
        live_label_->setText(tr(" LIVE"));
    if (plan_btn_)
        plan_btn_->setToolTip(plan::badge_tooltip());
    if (credits_label_)
        credits_label_->setToolTip(plan::credits_tooltip());
    if (upgrade_btn_) {
        upgrade_btn_->setText(tr("ENTERPRISE"));
        upgrade_btn_->setToolTip(tr("Fincept Terminal Enterprise — the private edition for firms"));
    }
    if (chat_mode_btn_) {
        // Keep the ⬡ glyph (U+2B21) as a visual icon; only the label after it
        // translates. Must use fromUtf8 to decode the UTF-8 bytes — wrapping
        // them in QStringLiteral widens each byte into its own UTF-16 unit and
        // renders as mojibake ("â¬¡").
        chat_mode_btn_->setText(QString::fromUtf8("\xe2\xac\xa1 ") + tr("CHAT"));
        chat_mode_btn_->setToolTip(tr("Switch to Chat Mode (F9)"));
        update_chat_badge(); // run counts in the tooltip / badges, in the new language
    }
    if (logout_btn_)
        logout_btn_->setText(tr("LOGOUT"));
    if (overflow_btn_) {
        overflow_btn_->setToolTip(tr("More — items that do not fit in the toolbar"));
        overflow_btn_->setAccessibleName(tr("More toolbar items"));
    }
    // Rebuild menus so the new translator applies to every QAction label.
    rebuild_menus();
    // Refresh user display so "FREE" / "---" placeholders pick up new locale.
    refresh_user_display();
}

void ToolBar::rebuild_menus() {
    if (!menu_bar_)
        return;
    menu_bar_->clear();
    menu_bar_->addMenu(build_file_menu());
    menu_bar_->addMenu(build_navigate_menu());
    menu_bar_->addMenu(build_view_menu());
    menu_bar_->addMenu(build_help_menu());
    // Reapply popup stylesheet after rebuild — refresh_theme normally does
    // this on theme change, but a pure language switch should also style
    // the freshly created submenus.
    for (auto* action : menu_bar_->actions())
        if (action->menu())
            action->menu()->setStyleSheet(popup_ss());
}

void ToolBar::refresh_theme() {
    setStyleSheet(
        QString("background:%1;border-bottom:1px solid %2;").arg(colors::BG_BASE()).arg(colors::BORDER_MED()));
    if (user_label_)
        user_label_->setMaximumWidth(metrics::width(120));
    if (credits_label_)
        credits_label_->setMaximumWidth(metrics::width(100));
    if (command_bar_)
        command_bar_->setMaximumWidth(metrics::width(280));
    if (menu_bar_) {
        menu_bar_->setStyleSheet(menu_ss());
        for (auto* action : menu_bar_->actions())
            if (action->menu())
                action->menu()->setStyleSheet(popup_ss());
    }
    for (auto* s : separators_)
        s->setStyleSheet(QString("color:%1;background:transparent;padding:0 3px;").arg(colors::TEXT_DIM()));
    auto lbl = [](QLabel* l, const QString& c, bool b = false) {
        if (l)
            l->setStyleSheet(QString("color:%1;%2background:transparent;").arg(c, b ? "font-weight:700;" : ""));
    };
    lbl(fincept_label_, colors::AMBER(), true);
    lbl(branding_label_, colors::TEXT_PRIMARY(), true);
    lbl(subtitle_label_, colors::TEXT_SECONDARY());
    lbl(live_dot_, colors::SUCCESS()); // connection state, not price direction
    lbl(live_label_, colors::SUCCESS(), true);
    lbl(clock_label_, colors::TEXT_PRIMARY());
    lbl(user_label_, colors::AMBER());
    lbl(credits_label_, colors::SUCCESS());
    // Plan badge. Free accounts get a subtle amber outline (tier="free", set in
    // refresh_user_display) — a quiet pointer to Pro, not a nag.
    if (plan_btn_)
        plan_btn_->setStyleSheet(QString("QPushButton{color:%1;background:transparent;border:1px solid transparent;"
                                         "padding:0 6px;font-weight:700;}"
                                         "QPushButton:hover{color:%2;}"
                                         "QPushButton[tier=\"free\"]{border-color:%3;}"
                                         "QPushButton[tier=\"free\"]:hover{border-color:%2;}")
                                     .arg(colors::TEXT_PRIMARY(), colors::AMBER(), colors::AMBER_DIM()));
    // Filled rather than outlined — the only solid button on the row, so the
    // Enterprise CTA reads as the primary action next to LOGOUT and CHAT. Its
    // text is the on-accent colour on both the accent and the dimmed hover fill.
    if (upgrade_btn_)
        upgrade_btn_->setStyleSheet(QString("QPushButton{background:%1;color:%2;border:1px solid %1;"
                                            "padding:0 8px;font-weight:700;}"
                                            "QPushButton:hover{background:%3;border-color:%1;color:%2;}")
                                        .arg(colors::AMBER(), colors::TEXT_ON_ACCENT(), colors::AMBER_DIM()));
    if (chat_mode_btn_)
        chat_mode_btn_->setStyleSheet(QString("QPushButton{background:transparent;color:%1;border:1px solid %2;"
                                              "padding:0 8px;font-weight:700;}"
                                              "QPushButton:hover{background:%2;color:%3;border-color:%1;}")
                                          .arg(colors::AMBER())
                                          .arg(colors::AMBER_DIM())
                                          .arg(colors::TEXT_ON_ACCENT()));
    if (logout_btn_)
        logout_btn_->setStyleSheet(QString("QPushButton{background:transparent;color:%1;border:1px solid %1;"
                                           "padding:0 8px;font-weight:700;}"
                                           "QPushButton:hover{background:%1;color:%2;border-color:%1;}")
                                       .arg(colors::DANGER())
                                       .arg(colors::TEXT_ON_ACCENT()));
    // Run state, not price direction: INFO = in progress, WARNING = needs the user.
    const QString badge_css = QStringLiteral("QLabel{color:%1;background:%2;border:1px solid %1;border-radius:2px;"
                                             "padding:0 4px;font-weight:700;}");
    if (chat_runs_badge_)
        chat_runs_badge_->setStyleSheet(badge_css.arg(colors::INFO(), colors::tint(QColor(colors::INFO()), 0.18)));
    if (chat_attention_badge_)
        chat_attention_badge_->setStyleSheet(
            badge_css.arg(colors::WARNING(), colors::tint(QColor(colors::WARNING()), 0.18)));
    if (overflow_btn_) {
        overflow_btn_->setStyleSheet(QString("QToolButton{background:transparent;border:1px solid %1;padding:0 4px;}"
                                             "QToolButton:hover{background:%2;border-color:%3;}"
                                             "QToolButton::menu-indicator{image:none;width:0;}")
                                         .arg(colors::BORDER_MED(), colors::BG_RAISED(), colors::BORDER_BRIGHT()));
        const int glyph = QFontMetrics(fonts::font(0)).height() * 3 / 4;
        overflow_btn_->setIconSize(QSize(glyph, glyph));
        if (auto* menu = overflow_btn_->menu())
            menu->setStyleSheet(popup_ss());
    }
    update_ai_status(); // the pill's colours and font follow the theme
    // Widths follow the font: re-fit the row.
    apply_responsive_layout(width());
}

void ToolBar::update_ai_status() {
    if (!ai_status_)
        return;
    const bool running = ai_running_ > 0;
    if (!running && !ai_finished_) {
        if (ai_status_->isVisible()) {
            ai_status_->setVisible(false);
            apply_responsive_layout(width());
        }
        return;
    }
    QString text;
    QString tip;
    if (running) {
        QString step = ai_step_;
        if (step.size() > 44)
            step = step.left(43) + QChar(0x2026);
        // U+25CF / U+25CB alternate: the dot blinks while the pill stays filled.
        text = (ai_pulse_on_ ? QString(QChar(0x25CF)) : QString(QChar(0x25CB))) + QLatin1Char(' ') +
               (step.isEmpty() ? tr("AI WORKING") : tr("AI WORKING") + QStringLiteral("  ·  ") + step);
        tip = step.isEmpty() ? tr("The AI is working on your request.")
                             : tr("The AI is working on your request: %1").arg(ai_step_);
    } else {
        text = QString(QChar(0x2713)) + QLatin1Char(' ') + tr("AI FINISHED");
        tip = tr("The AI has finished.");
    }
    const QString fill = running ? colors::AMBER() : colors::SUCCESS();
    // Restyled only when the state or the theme changed — not on every blink of the dot.
    const QString css = QString("color:%1;background:%2;font-weight:800;font-size:%3px;letter-spacing:0.5px;"
                                "padding:1px 9px;border-radius:2px;")
                            .arg(colors::BG_BASE(), fill)
                            .arg(fonts::px(11));
    if (ai_status_->styleSheet() != css)
        ai_status_->setStyleSheet(css);
    const bool resize = !ai_status_->isVisible() || ai_status_->text().size() != text.size();
    ai_status_->setText(text);
    ai_status_->setToolTip(tip);
    ai_status_->setAccessibleName(tip);
    ai_status_->setVisible(true);
    if (resize)
        apply_responsive_layout(width());
}

void ToolBar::update_chat_badge() {
    if (!chat_mode_btn_ || !chat_runs_badge_ || !chat_attention_badge_)
        return;
    const QString running = tr("%n agent run(s) in progress", nullptr, chat_active_runs_);
    const QString waiting = tr("%n agent run(s) waiting for your answer or approval", nullptr, chat_attention_runs_);
    chat_runs_badge_->setText(QString::number(chat_active_runs_));
    chat_runs_badge_->setToolTip(running);
    chat_runs_badge_->setAccessibleName(running);
    chat_attention_badge_->setText(QStringLiteral("!") + QString::number(chat_attention_runs_));
    chat_attention_badge_->setToolTip(waiting);
    chat_attention_badge_->setAccessibleName(waiting);
    QStringList counts;
    if (chat_active_runs_ > 0)
        counts << running;
    if (chat_attention_runs_ > 0)
        counts << waiting;
    const QString base = tr("Switch to Chat Mode (F9)");
    chat_mode_btn_->setToolTip(counts.isEmpty() ? base : base + QLatin1Char('\n') + counts.join(QLatin1Char('\n')));
    chat_mode_btn_->setAccessibleName(counts.isEmpty() ? tr("Chat Mode")
                                                       : tr("Chat Mode: %1").arg(counts.join(QStringLiteral(", "))));
    // Badge visibility (needs room next to CHAT) and widths: re-fit the row.
    apply_responsive_layout(width());
}

void ToolBar::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    apply_responsive_layout(e->size().width());
}

void ToolBar::apply_responsive_layout(int w) {
    // Fit the row from what each item really needs at the current font
    // (size hints come from font metrics + the item's stylesheet padding), not
    // from fixed window-width thresholds — those clipped the row at 24 px even
    // on a 1600 px window and at 14 px on a 1280 px one. Items give way in
    // priority order; collapsed actions stay reachable from the overflow menu.
    auto* hl = qobject_cast<QHBoxLayout*>(layout());
    if (in_responsive_layout_ || !hl || !overflow_btn_)
        return;
    // Not while the theme_changed handlers run: showing an item here (the
    // subtitle at a smaller font, the overflow button at a larger one) makes
    // Qt activate every layout up to the window and style the whole
    // application widget by widget — 1.5 s of a 3.5 s (24 -> 14 px) and of a
    // 4.1 s (14 -> 9 px) freeze, measured. The appearance_settled() connection
    // re-fits the row once the change is in.
    if (ThemeManager::instance().notifying())
        return;
    // The room is the host toolbar's row, not this widget's current width: if
    // the host ever sized this row to its (shrinking) size hint, deciding from
    // our own width would collapse one more group on every resize.
    if (auto* host = qobject_cast<QToolBar*>(parentWidget())) {
        QStyle* st = host->style();
        const int inset = 2 * (st->pixelMetric(QStyle::PM_ToolBarFrameWidth, nullptr, host) +
                               st->pixelMetric(QStyle::PM_ToolBarItemMargin, nullptr, host));
        w = std::max(w, host->contentsRect().width() - inset);
    }
    if (w <= 0)
        return;
    in_responsive_layout_ = true;

    auto sep_at = [this](int i) -> QWidget* { return i < separators_.size() ? separators_[i] : nullptr; };
    // Separators (by position): 0 command bar|brand, 1 LIVE|pins, 2 pins|clock,
    // 3 user|credits, 4 credits|plan, 5 ENTERPRISE|CHAT, 6 CHAT|LOGOUT. Each
    // group takes the separator that would otherwise be left dangling.
    struct Group {
        QList<QWidget*> widgets;
        bool actionable; // collapsing it shows the overflow button
    };
    const QList<Group> groups = {
        {{subtitle_label_}, false},
        // Status items, but ones the user reads: collapsed, they move into the
        // overflow menu like the actions do.
        {{clock_label_, sep_at(2)}, true},
        {{live_gap_, live_dot_, live_label_}, true},
        {{credits_label_, sep_at(4)}, true},
        {{user_label_, sep_at(3)}, true},
        {{upgrade_btn_}, true},
        {{fincept_label_, branding_label_, sep_at(1)}, false},
        {{chat_mode_btn_, chat_runs_badge_, chat_attention_badge_, sep_at(5)}, true},
        {{plan_btn_}, true},
        {{logout_btn_, sep_at(6)}, true},
    };

    auto wanted = [this](QWidget* wd) {
        if (wd == chat_runs_badge_)
            return chat_active_runs_ > 0;
        if (wd == chat_attention_badge_)
            return chat_attention_runs_ > 0;
        return wd != nullptr;
    };
    auto width_of = [&](QWidget* wd) -> int {
        if (!wd || !wanted(wd))
            return 0;
        wd->ensurePolished(); // stylesheet padding is part of the hint
        return std::min(wd->sizeHint().width(), wd->maximumWidth());
    };

    // Width with every group shown. Flexible items count at their floor: the
    // pins strip scrolls, the command bar keeps room to type, the menu bar
    // folds into its own » extension only once everything else is gone.
    const QMargins m = hl->contentsMargins();
    int full = m.left() + m.right();
    for (int i = 0; i < hl->count(); ++i) {
        QLayoutItem* item = hl->itemAt(i);
        if (QWidget* wd = item->widget()) {
            if (wd == overflow_btn_)
                continue; // added below when needed
            if (wd == pushpin_bar_)
                full += pushpin_bar_->minimumSizeHint().width();
            else if (wd == command_bar_)
                full += std::min(command_bar_->maximumWidth(), metrics::width(160));
            else
                full += width_of(wd);
        } else if (QSpacerItem* sp = item->spacerItem()) {
            full += sp->sizeHint().width();
        }
    }
    const int overflow_w = width_of(overflow_btn_);

    int hidden = 0;
    bool overflow_needed = false;
    int total = full;
    while (hidden < groups.size() && total + (overflow_needed ? overflow_w : 0) > w) {
        for (QWidget* wd : groups[hidden].widgets)
            total -= width_of(wd);
        overflow_needed = overflow_needed || groups[hidden].actionable;
        ++hidden;
    }

    for (int g = 0; g < groups.size(); ++g) {
        for (QWidget* wd : groups[g].widgets) {
            if (!wd)
                continue;
            const bool show = g >= hidden && wanted(wd);
            if (wd->isHidden() == show)
                wd->setVisible(show);
        }
    }
    if (overflow_btn_->isHidden() == overflow_needed)
        overflow_btn_->setVisible(overflow_needed);
    in_responsive_layout_ = false;
}

void ToolBar::fill_overflow_menu(QMenu* menu) {
    menu->clear();
    menu->setStyleSheet(popup_ss());
    // Status the row had no room for: the date and time (as of opening the
    // menu) and the connection state.
    if (clock_label_ && clock_label_->isHidden()) {
        update_clock();
        auto* a = menu->addAction(clock_label_->text());
        a->setEnabled(false);
    }
    if (live_label_ && live_label_->isHidden()) {
        auto* a = menu->addAction(live_dot_->text() + live_label_->text());
        a->setEnabled(false);
    }
    const auto& s = auth::AuthManager::instance().session();
    if (s.authenticated) {
        if (user_label_ && user_label_->isHidden()) {
            auto* a = menu->addAction(literal_ampersands(user_label_->toolTip()));
            a->setEnabled(false);
        }
        if (credits_label_ && credits_label_->isHidden()) {
            auto* a = menu->addAction(literal_ampersands(credits_label_->text()));
            a->setEnabled(false);
        }
    }
    auto add_separator = [menu]() {
        if (!menu->isEmpty() && !menu->actions().constLast()->isSeparator())
            menu->addSeparator();
    };
    add_separator();
    if (plan_btn_ && plan_btn_->isHidden())
        menu->addAction(tr("Plan: %1 — Plans && Pricing…").arg(literal_ampersands(plan_btn_->text())), this,
                        [this]() { emit plan_clicked(); });
    if (upgrade_btn_ && upgrade_btn_->isHidden())
        menu->addAction(tr("Fincept Terminal Enterprise…"), this, [this]() { emit upgrade_clicked(); });
    if (chat_mode_btn_ && chat_mode_btn_->isHidden()) {
        QString label = tr("Chat Mode\tF9");
        if (chat_attention_runs_ > 0)
            label = tr("Chat Mode — %n run(s) need you\tF9", nullptr, chat_attention_runs_);
        else if (chat_active_runs_ > 0)
            label = tr("Chat Mode — %n run(s) in progress\tF9", nullptr, chat_active_runs_);
        menu->addAction(label, this, [this]() { emit chat_mode_toggled(); });
    }
    if (logout_btn_ && logout_btn_->isHidden()) {
        add_separator();
        menu->addAction(tr("Logout"), this, [this]() { emit logout_clicked(); });
        menu->actions().constLast()->setProperty("fincept_agent_risk", "account"); // agents: signs out
    }
}

void ToolBar::update_clock() {
    auto dt = QDateTime::currentDateTime();
    clock_label_->setText(dt.toString("dd MMM yy").toUpper() + " " + dt.toString("HH:mm:ss"));
}

void ToolBar::refresh_user_display() {
    const auto& s = auth::AuthManager::instance().session();
    auto set_tier = [this](const QString& tier) {
        if (plan_btn_->property("tier").toString() == tier)
            return;
        plan_btn_->setProperty("tier", tier);
        plan_btn_->style()->unpolish(plan_btn_);
        plan_btn_->style()->polish(plan_btn_);
    };
    if (!s.authenticated) {
        user_label_->setText(QStringLiteral("---"));
        user_label_->setToolTip(QString());
        credits_label_->setText(QStringLiteral("---"));
        plan_btn_->setText(QStringLiteral("---"));
        set_tier(QString());
        apply_responsive_layout(width());
        return;
    }

    QString name = s.user_info.username.isEmpty() ? s.user_info.email : s.user_info.username;
    QFontMetrics fm(user_label_->font());
    user_label_->setText(fm.elidedText(name, Qt::ElideRight, user_label_->maximumWidth() - 4));
    user_label_->setToolTip(name);

    // Fractional balances are real (an AI call can cost 0.35 credits) — the
    // int cast showed 0.35 as "0 CR".
    credits_label_->setText(tr("%1 CR").arg(auth::format_credits(s.user_info.credit_balance)));
    credits_label_->setStyleSheet(
        QString("color:%1;background:transparent;")
            .arg(s.user_info.credit_balance > 0 ? colors::SUCCESS.get() : colors::DANGER.get()));

    // "FREE" / "PRO"; legacy paid tiers keep their own name.
    plan_btn_->setText(s.plan_label());
    set_tier(s.has_paid_plan() ? QStringLiteral("paid") : QStringLiteral("free"));
    apply_responsive_layout(width()); // the texts' widths changed
}

void ToolBar::add_nav_action(QMenu* menu, const QString& label, const QString& screen_id) {
    menu->addAction(literal_ampersands(label), this, [this, screen_id]() { emit navigate_to(screen_id); });
}

void ToolBar::add_act_action(QMenu* menu, const QString& label, const QString& action, const char* agent_risk) {
    QAction* act = menu->addAction(literal_ampersands(label), this, [this, action]() { emit action_triggered(action); });
    if (agent_risk && act)
        act->setProperty("fincept_agent_risk", QLatin1String(agent_risk));
}

QMenu* ToolBar::build_file_menu() {
    auto* m = new QMenu(tr("File"), this);
    m->setStyleSheet(popup_ss());
    add_act_action(m, tr("New Window"), QStringLiteral("new_window"));

    auto* monitors = m->addMenu(literal_ampersands(tr("Move to Monitor")));
    monitors->setStyleSheet(popup_ss());
    connect(monitors, &QMenu::aboutToShow, this, [this, monitors]() {
        monitors->clear();
        const auto screens = QGuiApplication::screens();
        if (screens.size() <= 1) {
            auto* only = monitors->addAction(tr("(single monitor)"));
            only->setEnabled(false);
            return;
        }
        int idx = 1;
        for (QScreen* s : screens) {
            // QScreen::name() is often an OS id (XWAYLAND0) — not user-facing.
            // Prefer manufacturer/model; otherwise a localised "Monitor N".
            const QString name = s->name();
            const QSize size = s->size();
            QString display = (s->manufacturer() + QLatin1Char(' ') + s->model()).trimmed();
            if (display.isEmpty())
                display = tr("Monitor %1").arg(idx);
            const QString mon_label =
                tr("%1. %2 (%3×%4)").arg(idx++).arg(display).arg(size.width()).arg(size.height());
            monitors->addAction(mon_label, this, [this, name]() {
                emit action_triggered(QString("move_to_monitor:%1").arg(name));
            });
        }
    });

    add_act_action(m, tr("Close Window"), QStringLiteral("close_window"));
    add_act_action(m, tr("Close All Windows"), QStringLiteral("close_all_windows"));
    m->addSeparator();
    add_act_action(m, tr("New Layout"), QStringLiteral("layout_new"));
    add_act_action(m, tr("Open Layout…"), QStringLiteral("layout_open"));
    add_act_action(m, tr("Save Layout"), QStringLiteral("layout_save"));
    add_act_action(m, tr("Save Layout As…"), QStringLiteral("layout_save_as"));
    m->addSeparator();
    add_act_action(m, tr("Import Layout"), QStringLiteral("import_data"));
    add_act_action(m, tr("Export Layout"), QStringLiteral("export_data"));
    m->addSeparator();
    add_nav_action(m, tr("File Manager"), QStringLiteral("file_manager"));
    m->addSeparator();
    add_act_action(m, tr("Refresh Panel"), QStringLiteral("refresh"));
    return m;
}

QMenu* ToolBar::build_navigate_menu() {
    const QString sheet = navigate_popup_ss();
    auto* m = new QMenu(tr("Navigate"), this);
    m->setStyleSheet(sheet);

    auto* markets = m->addMenu(literal_ampersands(tr("Markets & Data")));
    markets->setStyleSheet(sheet);
    add_nav_action(markets, tr("Economics"), QStringLiteral("economics"));
    add_nav_action(markets, tr("GOVT Data"), QStringLiteral("gov_data"));
    add_nav_action(markets, tr("DBnomics"), QStringLiteral("dbnomics"));
    add_nav_action(markets, tr("AKShare Data"), QStringLiteral("akshare"));
    add_nav_action(markets, tr("Asia Markets"), QStringLiteral("asia_markets"));
    add_nav_action(markets, tr("Relationship Map"), QStringLiteral("relationship_map"));

    auto* trading = m->addMenu(literal_ampersands(tr("Trading & Portfolio")));
    trading->setStyleSheet(sheet);
    add_nav_action(trading, tr("Equity Trading"), QStringLiteral("equity_trading"));
    add_nav_action(trading, tr("Alpha Arena"), QStringLiteral("alpha_arena"));
    add_nav_action(trading, tr("Prediction Markets"), QStringLiteral("polymarket"));
    add_nav_action(trading, tr("Derivatives"), QStringLiteral("derivatives"));
    add_nav_action(trading, tr("F&&O"), QStringLiteral("fno"));
    add_nav_action(trading, tr("Watchlist"), QStringLiteral("watchlist"));

    auto* crypto = m->addMenu(literal_ampersands(tr("Crypto")));
    crypto->setStyleSheet(sheet);
    add_nav_action(crypto, tr("Crypto Center"), QStringLiteral("crypto_center"));

    auto* research = m->addMenu(literal_ampersands(tr("Research & Intelligence")));
    research->setStyleSheet(sheet);
    add_nav_action(research, tr("Equity Research"), QStringLiteral("equity_research"));
    add_nav_action(research, tr("Screener"), QStringLiteral("screener"));
    add_nav_action(research, tr("Calendars"), QStringLiteral("calendars"));
    add_nav_action(research, tr("M&A Analytics"), QStringLiteral("ma_analytics"));
    add_nav_action(research, tr("Alt. Investments"), QStringLiteral("alt_investments"));
    add_nav_action(research, tr("Geopolitics"), QStringLiteral("geopolitics"));
    add_nav_action(research, tr("Maritime"), QStringLiteral("maritime"));
    add_nav_action(research, tr("Surface Analytics"), QStringLiteral("surface_analytics"));

    auto* tools = m->addMenu(literal_ampersands(tr("Tools")));
    tools->setStyleSheet(sheet);
    add_nav_action(tools, tr("Agent Config"), QStringLiteral("agent_config"));
    add_nav_action(tools, tr("MCP Servers"), QStringLiteral("mcp_servers"));
    add_nav_action(tools, tr("Data Mapping"), QStringLiteral("data_mapping"));
    add_nav_action(tools, tr("Data Sources"), QStringLiteral("data_sources"));
    add_nav_action(tools, tr("Report Builder"), QStringLiteral("report_builder"));
    add_nav_action(tools, tr("Excel"), QStringLiteral("excel"));
    add_nav_action(tools, tr("Trade Viz"), QStringLiteral("trade_viz"));
    add_nav_action(tools, tr("File Manager"), QStringLiteral("file_manager"));
    add_nav_action(tools, tr("Notes"), QStringLiteral("notes"));

    m->addSeparator();
    add_nav_action(m, tr("Docs"), QStringLiteral("docs"));
    add_nav_action(m, tr("Support"), QStringLiteral("support"));
    add_nav_action(m, tr("About"), QStringLiteral("about"));
    return m;
}

QMenu* ToolBar::build_view_menu() {
    auto* m = new QMenu(tr("View"), this);
    m->setStyleSheet(popup_ss());

    m->addAction(literal_ampersands(tr("Search…\tCtrl+K")), this, [this]() {
        if (command_bar_)
            command_bar_->activate();
    });
    m->addAction(literal_ampersands(tr("Component Browser")), this, [this]() {
        if (command_bar_)
            command_bar_->open_component_browser();
    });
    m->addSeparator();
    add_act_action(m, tr("Fullscreen\tF11"), QStringLiteral("fullscreen"));
    m->addSeparator();
    add_act_action(m, tr("Focus Mode\tF10"), QStringLiteral("focus_mode"));
    add_act_action(m, tr("Always on Top\tCtrl+Shift+T"), QStringLiteral("always_on_top"));
    m->addSeparator();

    auto* float_panel = m->addMenu(literal_ampersands(tr("Float Panel")));
    float_panel->setStyleSheet(popup_ss());
    add_act_action(float_panel, tr("Dashboard"), QStringLiteral("panel_dashboard"));
    add_act_action(float_panel, tr("Watchlist"), QStringLiteral("panel_watchlist"));
    add_act_action(float_panel, tr("News Feed"), QStringLiteral("panel_news"));
    add_act_action(float_panel, tr("Portfolio"), QStringLiteral("panel_portfolio"));
    add_act_action(float_panel, tr("Markets"), QStringLiteral("panel_markets"));
    float_panel->addSeparator();
    add_act_action(float_panel, tr("Crypto Trading"), QStringLiteral("panel_crypto"));
    add_act_action(float_panel, tr("Equity Trading"), QStringLiteral("panel_equity"));
    add_act_action(float_panel, tr("Algo Trading"), QStringLiteral("panel_algo"));
    float_panel->addSeparator();
    add_act_action(float_panel, tr("Equity Research"), QStringLiteral("panel_research"));
    add_act_action(float_panel, tr("Economics"), QStringLiteral("panel_economics"));
    add_act_action(float_panel, tr("Geopolitics"), QStringLiteral("panel_geopolitics"));
    add_act_action(float_panel, tr("AI Chat"), QStringLiteral("panel_ai_chat"));

    m->addSeparator();
    auto* quick = m->addMenu(literal_ampersands(tr("Quick Switch")));
    quick->setStyleSheet(popup_ss());
    add_act_action(quick, tr("Save Workspace…"), QStringLiteral("layout_save_as"));
    quick->addSeparator();

    auto* q_trading = quick->addMenu(literal_ampersands(tr("Trading")));
    q_trading->setStyleSheet(popup_ss());
    add_act_action(q_trading, tr("Crypto Trading"), QStringLiteral("perspective_trading"));
    add_act_action(q_trading, tr("Equity Trading"), QStringLiteral("perspective_equity"));
    add_act_action(q_trading, tr("Algo Trading"), QStringLiteral("perspective_algo"));

    auto* q_research = quick->addMenu(literal_ampersands(tr("Research")));
    q_research->setStyleSheet(popup_ss());
    add_act_action(q_research, tr("Equity Research"), QStringLiteral("perspective_research"));
    add_act_action(q_research, tr("Derivatives"), QStringLiteral("perspective_derivatives"));
    add_act_action(q_research, tr("F&&O"), QStringLiteral("perspective_fno"));
    add_act_action(q_research, tr("M&&A Analytics"), QStringLiteral("perspective_ma"));

    add_act_action(quick, tr("Portfolio View"), QStringLiteral("perspective_portfolio"));
    add_act_action(quick, tr("Markets View"), QStringLiteral("perspective_markets"));
    add_act_action(quick, tr("News View"), QStringLiteral("perspective_news"));

    auto* q_econ = quick->addMenu(literal_ampersands(tr("Economics && Data")));
    q_econ->setStyleSheet(popup_ss());
    add_act_action(q_econ, tr("Economics"), QStringLiteral("perspective_economics"));
    add_act_action(q_econ, tr("Data Sources"), QStringLiteral("perspective_data"));

    add_act_action(quick, tr("Geopolitics View"), QStringLiteral("perspective_geopolitics"));

    auto* q_ai = quick->addMenu(literal_ampersands(tr("AI && Quant")));
    q_ai->setStyleSheet(popup_ss());
    add_act_action(q_ai, tr("Quant Lab"), QStringLiteral("perspective_quant"));
    add_act_action(q_ai, tr("AI Chat"), QStringLiteral("perspective_ai"));

    add_act_action(quick, tr("Tools View"), QStringLiteral("perspective_tools"));

    m->addSeparator();
    add_act_action(m, tr("Refresh Screen\tF5"), QStringLiteral("refresh"));
    add_act_action(m, tr("Take Screenshot\tCtrl+P"), QStringLiteral("screenshot"));
    return m;
}

QMenu* ToolBar::build_help_menu() {
    auto* m = new QMenu(tr("Help"), this);
    m->setStyleSheet(popup_ss());
    add_nav_action(m, tr("Help Center"), QStringLiteral("help"));
    add_nav_action(m, tr("Documentation"), QStringLiteral("docs"));
    add_nav_action(m, tr("Report a Problem"), QStringLiteral("support"));
    add_act_action(m, tr("Check for Updates"), QStringLiteral("check_updates"));
    add_nav_action(m, tr("About Fincept"), QStringLiteral("about"));
    m->addSeparator();
    add_nav_action(m, tr("Terms of Service"), QStringLiteral("terms"));
    add_nav_action(m, tr("Privacy Policy"), QStringLiteral("privacy"));
    add_nav_action(m, tr("Trademarks"), QStringLiteral("trademarks"));
    m->addSeparator();
    m->addAction(literal_ampersands(tr("Plans && Pricing…")), this, [this]() { emit plan_clicked(); });
    m->addSeparator();
    add_act_action(m, tr("Logout"), QStringLiteral("logout"), "account");
    return m;
}

} // namespace fincept::ui
