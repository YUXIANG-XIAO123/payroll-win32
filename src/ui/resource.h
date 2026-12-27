#pragma once

// PayrollWin32 · 控件与资源 ID（M1 主窗口骨架）
//
// 约定：
//   - 控件 ID 从 1001 起，避开 IDOK / IDCANCEL / IDC_STATIC 等系统预定义值；
//   - 仅使用 #define，便于后续对话框资源脚本（.rc）与 C++ 代码共用；
//   - 主窗口控件 ID 位于 1001–1099 区间，后续页面控件从 1100 起顺延。

#define IDC_HEADER_TITLE    1001  // 顶部标题 STATIC
#define IDC_ROLE_LABEL      1002  // 「当前角色：」标签 STATIC
#define IDC_ROLE_COMBO      1003  // 角色下拉框 COMBOBOX（管理员 / 录入员 / 员工）
#define IDC_NAV_LIST        1004  // 左侧导航 LISTBOX
#define IDC_PAGE_PANEL      1005  // 右侧页面容器面板 STATIC（白色背景 + 边框）
#define IDC_PAGE_TEXT       1006  // 右侧页面占位文字 STATIC
#define IDC_STATUS_BAR      1007  // 底部状态栏 msctls_statusbar32
#define IDC_USER_LABEL      1008  // 顶部「当前用户：角色 账号」标签 STATIC
#define IDC_SWITCH_USER     1009  // 顶部「切换账号」按钮 BUTTON
