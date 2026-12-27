// PayrollWin32 · 报表页面实现（M3 占位）
//
// M4 将在此实现：月度薪酬汇总报表、员工薪资对比柱状图（GDI 双缓冲）、CSV 导出。
// 当前仅展示说明文字；数据已可在「月度结算」页预览与结算。
#include "reports_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <string>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollReportsPage";

// 控件 ID（1500–1509，仅本页面窗口内有效）
constexpr int kIdTitle = 1501;
constexpr int kIdDesc = 1502;
constexpr int kIdHint = 1503;

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kDescTopDip = 40;
constexpr int kDescHeightDip = 44;
constexpr int kHintHeightDip = 30;
constexpr int kHintMinTopDip = 96;

HMENU ToMenuId(int id) {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

HWND NewStatic(HWND parent, HINSTANCE instance, int id, const wchar_t* text, DWORD extraStyle) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

} // namespace

const wchar_t* ReportsPage::ClassName() const {
    return kClassName;
}

bool ReportsPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    m_title = NewStatic(parent, instance, kIdTitle, L"报表", SS_LEFT | SS_CENTERIMAGE);
    m_desc = NewStatic(
        parent, instance, kIdDesc,
        L"月度薪酬报表与员工薪资柱状图将在下一阶段（M4）接入；当前数据已可在『月度结算』页预览与结算。",
        SS_LEFT);
    m_hint = NewStatic(parent, instance, kIdHint,
                       L"（M4 阶段将在此展示月度汇总报表、CSV 导出与员工薪资柱状图）",
                       SS_CENTER | SS_CENTERIMAGE);

    if (m_title == nullptr || m_desc == nullptr || m_hint == nullptr) {
        return false;
    }
    ApplyFont(m_title);
    ApplyFont(m_desc);
    ApplyFont(m_hint);
    return true;
}

void ReportsPage::OnLayout(const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    auto place = [](HWND control, int cx, int cy, int cw, int ch) {
        if (control != nullptr) {
            MoveWindow(control, cx, cy, cw > 0 ? cw : 0, ch > 0 ? ch : 0, TRUE);
        }
    };

    const int margin = Dip(kMarginDip);
    int contentW = width - 2 * margin;
    if (contentW < 0) {
        contentW = 0;
    }

    place(m_title, margin, Dip(kTitleTopDip), contentW, Dip(kTitleHeightDip));
    place(m_desc, margin, Dip(kDescTopDip), contentW, Dip(kDescHeightDip));

    // 占位提示垂直居中（窗口过矮时不低于说明文字）
    const int hintH = Dip(kHintHeightDip);
    int hintTop = (height - hintH) / 2;
    const int hintMinTop = Dip(kHintMinTopDip);
    if (hintTop < hintMinTop) {
        hintTop = hintMinTop;
    }
    place(m_hint, margin, hintTop, contentW, hintH);
}

void ReportsPage::OnRefresh() {
    // 占位页无数据刷新逻辑
}

void ReportsPage::OnRoleChanged() {
    // 占位页无角色相关操作
}

} // namespace payroll::ui
