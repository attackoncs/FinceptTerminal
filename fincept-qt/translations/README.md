# 翻译与界面文案（i18n）

## 原则

| 放哪里 | 放什么 |
|:---|:---|
| C++ `tr()` / `QT_TRANSLATE_NOOP` / `QCoreApplication::translate` | 菜单、Tab、Dock 标题等界面文案的英文源串 |
| `translations/fincept_<locale>.ts` | 各语言译文，按 Qt context 分组 |

英文是 Qt 源语言：未安装 translator 或选 English 时，界面显示 `tr()` 源串。

## 主要 context

| Context | 用途 |
|:---|:---|
| `fincept::ui::TabBar` | 顶栏 Tab（见 `TabBarCatalog`） |
| `fincept::DockScreenRouter` | Dock 屏标题（`title_for_id`） |
| `fincept::ui::ToolBar` | File / Navigate / View / Help 菜单 |

## 新增菜单项 / 屏标题

1. 在对应 C++ 里用 `tr("English msgid")`（或 `TabBarCatalog` / `title_for_id` 表）
2. 跑 `lupdate` 或手工在各 `fincept_*.ts` 同 context 补 `<message>`
3. 重新编译（`lrelease` 打进二进制）

## 构建

`qt6_add_lrelease` 把 `translations/fincept_*.ts` 编成 `.qm` 并嵌入 `: /i18n/`。
