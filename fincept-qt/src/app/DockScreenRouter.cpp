// src/app/DockScreenRouter.cpp
//
// Core: screen/factory registration, title_for_id, group badges,
// find_dock_widget, all_screen_ids, eventFilter, panel_uuid_for, screen-state
// save/restore, apply_ads_theme. Other concerns:
//   - DockScreenRouter_Navigation.cpp  — navigate / tab_into / add_alongside ...
//   - DockScreenRouter_PanelOps.cpp    — duplicate / tear-off / tile / move
//   - DockScreenRouter_Materialize.cpp — dock-widget construction + lazy materialise
#include "app/DockScreenRouter.h"
#include "ui/theme/Theme.h"

#include "app/WindowFrame.h"
#include "auth/InactivityGuard.h"
#include "core/components/PopularityTracker.h"
#include "core/config/ProfileManager.h"
#include "core/keys/WindowCycler.h"
#include "core/logging/Logger.h"
#include "core/panel/PanelHandle.h"
#include "core/panel/PanelRegistry.h"
#include "core/session/ScreenStateManager.h"
#include "core/session/SessionManager.h"
#include "core/symbol/IGroupLinked.h"
#include "core/symbol/SymbolContext.h"
#include "core/symbol/SymbolGroupRegistry.h"
#include "core/symbol/SymbolRef.h"
#include "core/window/WindowRegistry.h"
#include "screens/common/IStatefulScreen.h"
#include "ui/widgets/GroupBadge.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSet>
#include <QSettings>
#include <QVBoxLayout>

#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>
#include <DockWidgetTab.h>

namespace fincept {

QString DockScreenRouter::title_for_id(const QString& id) {
    // English msgid → fincept::DockScreenRouter in fincept_*.ts.
    static const QHash<QString, QString> kTitles = {
        {QStringLiteral("dashboard"), QStringLiteral("Dashboard")},
        {QStringLiteral("markets"), QStringLiteral("Markets")},
        {QStringLiteral("crypto_trading"), QStringLiteral("Crypto Trading")},
        {QStringLiteral("equity_trading"), QStringLiteral("Equity Trading")},
        {QStringLiteral("algo_trading"), QStringLiteral("Algo Trading")},
        {QStringLiteral("backtesting"), QStringLiteral("Backtesting")},
        {QStringLiteral("portfolio"), QStringLiteral("Portfolio")},
        {QStringLiteral("watchlist"), QStringLiteral("Watchlist")},
        {QStringLiteral("news"), QStringLiteral("News")},
        {QStringLiteral("ai_chat"), QStringLiteral("AI Chat")},
        {QStringLiteral("equity_research"), QStringLiteral("Equity Research")},
        {QStringLiteral("economics"), QStringLiteral("Economics")},
        {QStringLiteral("dbnomics"), QStringLiteral("DBnomics")},
        {QStringLiteral("akshare"), QStringLiteral("AkShare Data")},
        {QStringLiteral("asia_markets"), QStringLiteral("Asia Markets")},
        {QStringLiteral("geopolitics"), QStringLiteral("Geopolitics")},
        {QStringLiteral("gov_data"), QStringLiteral("Gov Data")},
        {QStringLiteral("maritime"), QStringLiteral("Maritime")},
        {QStringLiteral("polymarket"), QStringLiteral("Prediction Markets")},
        {QStringLiteral("relationship_map"), QStringLiteral("Relationship Map")},
        {QStringLiteral("derivatives"), QStringLiteral("Derivatives")},
        {QStringLiteral("fno"), QStringLiteral("F&O")},
        {QStringLiteral("screener"), QStringLiteral("Screener")},
        {QStringLiteral("calendars"), QStringLiteral("Calendars")},
        {QStringLiteral("crypto_center"), QStringLiteral("Crypto Center")},
        {QStringLiteral("alt_investments"), QStringLiteral("Alt Investments")},
        {QStringLiteral("ma_analytics"), QStringLiteral("M&A Analytics")},
        {QStringLiteral("surface_analytics"), QStringLiteral("Surface Analytics")},
        {QStringLiteral("quantlib"), QStringLiteral("QuantLib")},
        {QStringLiteral("ai_quant_lab"), QStringLiteral("AI Quant Lab")},
        {QStringLiteral("alpha_arena"), QStringLiteral("Alpha Arena")},
        {QStringLiteral("agent_config"), QStringLiteral("Agent Config")},
        {QStringLiteral("agent_workbench"), QStringLiteral("Agent Workbench")},
        {QStringLiteral("mcp_servers"), QStringLiteral("MCP Servers")},
        {QStringLiteral("node_editor"), QStringLiteral("Node Editor")},
        {QStringLiteral("code_editor"), QStringLiteral("Code Editor")},
        {QStringLiteral("excel"), QStringLiteral("Excel")},
        {QStringLiteral("report_builder"), QStringLiteral("Report Builder")},
        {QStringLiteral("trade_viz"), QStringLiteral("Trade Viz")},
        {QStringLiteral("data_sources"), QStringLiteral("Data Sources")},
        {QStringLiteral("data_mapping"), QStringLiteral("Data Mapping")},
        {QStringLiteral("file_manager"), QStringLiteral("File Manager")},
        {QStringLiteral("notes"), QStringLiteral("Notes")},
        {QStringLiteral("docs"), QStringLiteral("Docs")},
        {QStringLiteral("support"), QStringLiteral("Support")},
        {QStringLiteral("about"), QStringLiteral("About")},
        {QStringLiteral("profile"), QStringLiteral("Profile")},
        {QStringLiteral("settings"), QStringLiteral("Settings")},
        {QStringLiteral("contact"), QStringLiteral("Contact")},
        {QStringLiteral("terms"), QStringLiteral("Terms")},
        {QStringLiteral("privacy"), QStringLiteral("Privacy")},
        {QStringLiteral("trademarks"), QStringLiteral("Trademarks")},
        {QStringLiteral("help"), QStringLiteral("Help")},
    };
    const QString msgid = kTitles.value(id);
    if (msgid.isEmpty())
        return id;
    return tr(msgid.toUtf8().constData());
}

DockScreenRouter::DockScreenRouter(ads::CDockManager* manager, QObject* parent) : QObject(parent), manager_(manager) {
    // Route SymbolContext broadcasts to the matching IGroupLinked screens.
    // One central listener per router — cheaper and easier to reason about
    // than per-screen connections, and it gives us a single filter point
    // for source-suppression (skip re-delivery to the publisher).
    connect(&SymbolContext::instance(), &SymbolContext::group_symbol_changed, this,
            &DockScreenRouter::on_group_symbol_changed_external);
}

void DockScreenRouter::on_group_symbol_changed_external(SymbolGroup g, const SymbolRef& ref, QObject* source) {
    // Iterate a copy: a screen's handler may navigate/materialise another screen,
    // which inserts into group_linked_ and would invalidate a live iterator.
    const auto linked_snapshot = group_linked_;
    for (auto it = linked_snapshot.cbegin(); it != linked_snapshot.cend(); ++it) {
        IGroupLinked* linked = it.value();
        // screens_ is the source of truth for live screens: an entry here whose
        // screen has been torn down (moved to another frame) is stale and its
        // raw pointer must not be touched.
        if (!linked || !screens_.contains(it.key()) || linked->group() != g)
            continue;
        auto* as_obj = dynamic_cast<QObject*>(linked);
        if (as_obj && as_obj == source)
            continue; // skip feedback to the publisher
        linked->on_group_symbol_changed(ref);
    }
}

// ── First-run default link group ─────────────────────────────────────────────
// Symbol linking was invisible until the user discovered the tab badge: every panel started
// unlinked. Until the user assigns a group themselves, the core symbol screens join group A so
// picking a ticker in one (Watchlist, Markets, Research, Trading) moves the others. A per-profile
// settings flag, set by the first manual badge change, ends the auto-assignment for good.
namespace dock_router_link_defaults {

bool joins_default_group(const QString& dock_id) {
    QString type_id = dock_id;
    const int dup = type_id.indexOf(QLatin1String("#dup"));
    if (dup > 0)
        type_id = type_id.left(dup);
    static const QSet<QString> kTypes = {QStringLiteral("watchlist"), QStringLiteral("equity_research"),
                                         QStringLiteral("equity_trading"), QStringLiteral("news"),
                                         QStringLiteral("markets")};
    return kTypes.contains(type_id);
}

QString user_configured_key() {
    const QString profile_group = ProfileManager::instance().settings_group();
    const QString tail = QStringLiteral("symbol_groups/user_configured_links");
    return profile_group.isEmpty() ? tail : profile_group + QLatin1Char('/') + tail;
}

bool user_configured_links() {
    return QSettings().value(user_configured_key(), false).toBool();
}

void mark_user_configured_links() {
    QSettings s;
    if (!s.value(user_configured_key(), false).toBool())
        s.setValue(user_configured_key(), true);
}

} // namespace dock_router_link_defaults

void DockScreenRouter::set_pending_link_group(const QString& id, SymbolGroup group) {
    if (group == SymbolGroup::None)
        pending_link_groups_.remove(id);
    else
        pending_link_groups_.insert(id, group);
}

QWidget* DockScreenRouter::wrap_with_group_badge(const QString& id, QWidget* screen) {
    // The badge now lives inside the ADS tab title (next to close/float),
    // not inside the screen content area. Wrapping happens in
    // attach_group_badge_to_tab() after the CDockWidget is constructed —
    // this function is now a pass-through that just records the linked
    // pointer if the screen opts in. Existing call sites are unchanged.
    if (!screen)
        return screen;
    if (auto* linked = dynamic_cast<IGroupLinked*>(screen)) {
        group_linked_[id] = linked;
        // A group saved with the restored layout wins over the default rule.
        const auto pending = pending_link_groups_.constFind(id);
        if (pending != pending_link_groups_.constEnd()) {
            const SymbolGroup saved = pending.value();
            pending_link_groups_.erase(pending);
            if (linked->group() == SymbolGroup::None && SymbolGroupRegistry::instance().enabled(saved))
                linked->set_group(saved);
        }
        // Before the badge is built, so it shows the group. Only a screen with no group of its own.
        if (linked->group() == SymbolGroup::None && dock_router_link_defaults::joins_default_group(id) &&
            SymbolGroupRegistry::instance().enabled(SymbolGroup::A) &&
            !dock_router_link_defaults::user_configured_links()) {
            linked->set_group(SymbolGroup::A);
            LOG_DEBUG("DockRouter", QString("Default link group A for '%1'").arg(id));
        }
    }
    attach_group_badge_to_tab(id, screen);
    return screen;
}

void DockScreenRouter::attach_group_badge_to_tab(const QString& id, QWidget* screen) {
    auto* dw = dock_widgets_.value(id, nullptr);
    if (!dw)
        return;
    auto* tab = dw->tabWidget();
    if (!tab)
        return;
    auto* layout = qobject_cast<QBoxLayout*>(tab->layout());
    if (!layout)
        return; // ADS layout not built yet — caller will retry on materialise

    // If a badge already exists (placeholder phase, or duplicate call), tear
    // it down so we can re-wire with the real screen's linked pointer. The
    // re-create is cheaper than juggling state in the existing widget.
    if (auto* existing = tab->findChild<ui::GroupBadge*>("dockTabBadge")) {
        layout->removeWidget(existing);
        existing->deleteLater();
    }

    auto* linked = dynamic_cast<IGroupLinked*>(screen);

    auto* badge = new ui::GroupBadge(tab);
    badge->setObjectName("dockTabBadge");
    badge->set_group_silent(linked ? linked->group() : SymbolGroup::None);
    if (!linked) {
        // Non-linked panel: still show the badge so the control is uniform,
        // but disable interaction — there is no IGroupLinked target.
        badge->setEnabled(false);
        badge->setToolTip(tr("This panel doesn't support symbol groups"));
    }
    // Insert at index 0 — before the icon/title label.
    layout->insertWidget(0, badge);
    layout->insertSpacing(1, 6);

    if (!linked) {
        // No further wiring; the tab badge is decorative for this panel.
        group_badges_[id] = badge;
        return;
    }

    connect(badge, &ui::GroupBadge::group_change_requested, this, [linked, badge](SymbolGroup g) {
        // The user has chosen groups themselves: stop the first-run default assignment.
        dock_router_link_defaults::mark_user_configured_links();
        linked->set_group(g);
        badge->set_group_silent(g);
        // If the new group already has an active symbol, push it
        // into the newly-linked screen immediately. Otherwise seed
        // the group from the screen's current symbol.
        const SymbolRef group_sym = SymbolContext::instance().group_symbol(g);
        if (group_sym.is_valid()) {
            linked->on_group_symbol_changed(group_sym);
        } else if (g != SymbolGroup::None) {
            const SymbolRef own = linked->current_symbol();
            if (own.is_valid())
                SymbolContext::instance().set_group_symbol(g, own, dynamic_cast<QObject*>(linked));
        }
    });

    group_badges_[id] = badge;
}

void DockScreenRouter::register_screen(const QString& id, QWidget* screen) {
    // Store the screen widget — the CDockWidget is only created on first navigate().
    // This prevents all eagerly registered screens from appearing at startup.
    if (screen)
        screen->setProperty(kScreenIdProperty, id); // see instance_count()
    screens_[id] = screen;
    factories_.remove(id);
}

void DockScreenRouter::register_factory(const QString& id, ScreenFactory factory) {
    factories_[id] = std::move(factory);
}

ads::CDockWidget* DockScreenRouter::find_dock_widget(const QString& id) const {
    return dock_widgets_.value(screen_alias::canonical(id), nullptr);
}

QStringList DockScreenRouter::all_screen_ids() const {
    QStringList ids;
    ids.reserve(dock_widgets_.size() + factories_.size());
    for (auto it = dock_widgets_.cbegin(); it != dock_widgets_.cend(); ++it)
        ids.append(it.key());
    for (auto it = factories_.cbegin(); it != factories_.cend(); ++it) {
        if (!ids.contains(it.key()))
            ids.append(it.key());
    }
    // Old ids that live on as aliases stay findable (MCP ui_open, the palettes):
    // opening one opens its screen on the alias's section.
    for (const QString& alias : screen_alias::alias_ids()) {
        if (factories_.contains(screen_alias::canonical(alias)) && !ids.contains(alias))
            ids.append(alias);
    }
    return ids;
}

bool DockScreenRouter::eventFilter(QObject* obj, QEvent* event) {
    // Phase 12 — right-click context menu on any installed tab/label. Handled
    // first so we don't gate on QLabel-only below (the tab widget itself is
    // also a watched object now).
    if (event->type() == QEvent::ContextMenu) {
        const QString id = obj->property("dock_id").toString();
        if (!id.isEmpty() && dock_widgets_.contains(id)) {
            auto* cm = static_cast<QContextMenuEvent*>(event);
            show_tab_context_menu(id, cm->globalPos());
            return true;
        }
    }

    if (event->type() != QEvent::MouseButtonDblClick)
        return QObject::eventFilter(obj, event);

    auto* lbl = qobject_cast<QLabel*>(obj);
    if (!lbl)
        return QObject::eventFilter(obj, event);

    const QString id = lbl->property("dock_id").toString();
    auto* dw = dock_widgets_.value(id, nullptr);
    if (!dw)
        return QObject::eventFilter(obj, event);

    // Show a QLineEdit overlaid on the label for inline rename.
    // Parent it to the label's parent (the tab frame) so geometry is correct.
    QWidget* tab_frame = lbl->parentWidget();
    auto* editor = new QLineEdit(tab_frame);
    editor->setText(dw->windowTitle());
    editor->selectAll();
    editor->setFrame(false);
    editor->setStyleSheet(QString("QLineEdit{"
                                  "  background:%1;"
                                  "  color:%2;"
                                  "  border:1px solid %3;"
                                  "  padding:0 4px;"
                                  "  font-size:" +
                                  ui::fonts::px(-3) +
                                  "px;"
                                  "  selection-background-color:%3;"
                                  "  selection-color:%4;"
                                  "}")
                              .arg(ui::colors::BG_RAISED(), ui::colors::TEXT_PRIMARY(), ui::colors::AMBER(),
                                   ui::colors::TEXT_ON_ACCENT()));
    // Map label rect into the tab frame's coordinate space
    editor->setGeometry(tab_frame->mapFromGlobal(lbl->mapToGlobal(QPoint(0, 0))).x(), 2, lbl->width(),
                        tab_frame->height() - 4);
    editor->show();
    editor->raise();
    editor->setFocus();

    auto commit = [dw, editor]() {
        const QString name = editor->text().trimmed();
        if (!name.isEmpty()) {
            // setWindowTitle on CDockWidget propagates to the tab label via
            // Qt's QEvent::WindowTitleChange handling inside CDockWidget.
            dw->setWindowTitle(name);
        }
        editor->deleteLater();
    };

    connect(editor, &QLineEdit::returnPressed, editor, commit);
    connect(editor, &QLineEdit::editingFinished, editor, commit);

    // Cancel on Escape via a local event filter
    struct EscFilter : QObject {
        QLineEdit* ed;
        explicit EscFilter(QLineEdit* e) : QObject(e), ed(e) {}
        bool eventFilter(QObject*, QEvent* e) override {
            if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
                ed->deleteLater();
                return true;
            }
            return false;
        }
    };
    editor->installEventFilter(new EscFilter(editor));

    return true; // consume double-click so ADS doesn't float the widget
}

DockScreenRouter::~DockScreenRouter() {
    // Phase 4b cleanup: unregister every panel this router owns so the
    // PanelRegistry doesn't keep stale entries pointing at this frame
    // after WindowFrame destruction.
    for (auto it = instance_ids_.constBegin(); it != instance_ids_.constEnd(); ++it)
        PanelRegistry::instance().unregister_panel(it.value());
    instance_ids_.clear();
}

PanelInstanceId DockScreenRouter::panel_uuid_for(const QString& id) const {
    return instance_ids_.value(id);
}

void DockScreenRouter::save_tab_title(const QString& id, const QString& title) {
    SessionManager::instance().save_tab_state("title/" + id, {{"title", title}});
}

QString DockScreenRouter::load_tab_title(const QString& id) const {
    const auto state = SessionManager::instance().load_tab_state("title/" + id);
    return state.value("title").toString();
}

// ── Screen state persistence (IStatefulScreen opt-in) ────────────────────────

void DockScreenRouter::save_screen_state(const QString& id) {
    auto* screen = screens_.value(id, nullptr);
    if (!screen)
        return;
    auto* stateful = dynamic_cast<screens::IStatefulScreen*>(screen);
    if (!stateful)
        return;

    // Phase 4c: prefer the UUID-keyed save path so two open panels of the
    // same screen type (e.g. two watchlists) get distinct rows in
    // screen_state. Fall back to the legacy screen-key path only if no
    // PanelInstanceId has been minted for this id — that would indicate
    // a screen registered before create_dock_widget() ran (shouldn't
    // happen in practice; defensive).
    const PanelInstanceId uuid = panel_uuid_for(id);
    if (!uuid.is_null()) {
        ScreenStateManager::instance().save_now_by_uuid(stateful, uuid.to_string());
    } else {
        LOG_DEBUG("DockRouter",
                  QString("save_screen_state('%1'): no PanelInstanceId, falling back to screen-key path").arg(id));
        ScreenStateManager::instance().save_now(stateful);
    }
}

void DockScreenRouter::restore_screen_state(const QString& id) {
    auto* screen = screens_.value(id, nullptr);
    if (!screen)
        return;
    auto* stateful = dynamic_cast<screens::IStatefulScreen*>(screen);
    if (!stateful)
        return;

    // Phase 4c: load via the UUID-keyed path; restore_by_uuid falls back to
    // the legacy screen_key path internally on first run for users
    // upgrading, so no state is lost across the migration.
    const PanelInstanceId uuid = panel_uuid_for(id);
    if (!uuid.is_null()) {
        ScreenStateManager::instance().restore_by_uuid(stateful, uuid.to_string(), /*fallback_to_screen_key=*/true);
    } else {
        LOG_DEBUG("DockRouter",
                  QString("restore_screen_state('%1'): no PanelInstanceId, falling back to screen-key path").arg(id));
        ScreenStateManager::instance().restore(stateful);
    }
}

int DockScreenRouter::flush_all_screen_states() {
    int flushed = 0;
    // screens_ holds every MATERIALIZED screen widget (closed-but-not-yet-
    // dematerialised included). Synchronously persist each stateful one so a
    // tab that's still on screen at quit doesn't lose its config. Closed tabs
    // were already saved through the visibilityChanged(false) hide path.
    for (auto it = screens_.cbegin(); it != screens_.cend(); ++it) {
        auto* stateful = dynamic_cast<screens::IStatefulScreen*>(it.value());
        if (!stateful)
            continue;
        const PanelInstanceId uuid = panel_uuid_for(it.key());
        if (!uuid.is_null())
            ScreenStateManager::instance().save_now_by_uuid_sync(stateful, uuid.to_string());
        else
            ScreenStateManager::instance().save_now_sync(stateful);
        ++flushed;
    }
    // Anything still inside the debounce window that is not an open panel of
    // this router (another window's screen, a non-panel IStatefulScreen) is
    // written now too — the async flush would race process exit.
    ScreenStateManager::instance().flush_pending_sync();
    LOG_DEBUG("DockRouter", QString("Screen states persisted count=%1").arg(flushed));
    return flushed;
}

void DockScreenRouter::apply_ads_theme() {
    // ADS's CSS (build_ads_qss on CDockManager) handles all ADS widget styling.
    // This function ensures tab widgets and labels don't have stale widget-level
    // QSS that could interfere with ADS's CSS cascade, and forces hidden tabs
    // visible (they can get stuck hidden after ensure_all_registered()).
    for (auto* dw : manager_->dockWidgetsMap()) {
        if (auto* tab = dw->tabWidget()) {
            if (!tab->styleSheet().isEmpty())
                tab->setStyleSheet(QString());
            if (tab->isHidden() && !dw->isClosed())
                tab->setVisible(true);
            for (auto* lbl : tab->findChildren<QLabel*>()) {
                if (!lbl->styleSheet().isEmpty())
                    lbl->setStyleSheet(QString());
            }
        }
    }
}

} // namespace fincept
