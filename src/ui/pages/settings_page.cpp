// PayrollWin32 · 薪酬设置页面实现
//
// 上半部分：薪酬等级表（级别 1–10）维护；下半部分：出勤奖励等级表（等级 1–3）维护。
// 仅管理员可编辑；录入员/员工只读。所有读写经 app::SettingsService。
#include "settings_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <cmath>
#include <cstddef>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollSettingsPage";

// 控件 ID（1200–1249，仅本页面窗口内有效）
constexpr int kIdTitle = 1201;
constexpr int kIdDesc = 1202;

constexpr int kIdSalaryList = 1210;
constexpr int kIdSalaryHint = 1211;
constexpr int kIdSalaryLevelLabel = 1212;
constexpr int kIdSalaryLevelCombo = 1213;
constexpr int kIdSalaryAmountLabel = 1214;
constexpr int kIdSalaryAmountEdit = 1215;
constexpr int kIdSalarySave = 1216;

constexpr int kIdBonusList = 1220;
constexpr int kIdBonusHint = 1221;
constexpr int kIdBonusLevelLabel = 1222;
constexpr int kIdBonusLevelCombo = 1223;
constexpr int kIdBonusAmountLabel = 1224;
constexpr int kIdBonusAmountEdit = 1225;
constexpr int kIdBonusSave = 1226;

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kDescTopDip = 38;
constexpr int kDescHeightDip = 20;
constexpr int kSectionTopDip = 66;
constexpr int kBottomMarginDip = 12;
constexpr int kSectionGapDip = 12;
constexpr int kListColumn0WidthDip = 120;

constexpr int kSalaryLevelCount = 10;
constexpr int kBonusLevelCount = 3;

HMENU ToMenuId(int id) {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

std::string TrimAscii(const std::string& text) {
    auto isSpace = [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isSpace(text[begin])) {
        ++begin;
    }
    while (end > begin && isSpace(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

// 解析非负金额：仅接受数字与小数点，必须完整消费输入且结果为有限非负数。
bool ParseAmount(const std::string& text, double& value) {
    const std::string trimmed = TrimAscii(text);
    if (trimmed.empty()) {
        return false;
    }
    bool hasDigit = false;
    for (char ch : trimmed) {
        if (ch >= '0' && ch <= '9') {
            hasDigit = true;
        } else if (ch != '.') {
            return false;
        }
    }
    if (!hasDigit) {
        return false;
    }
    try {
        std::size_t used = 0;
        const double parsed = std::stod(trimmed, &used);
        if (used != trimmed.size() || !std::isfinite(parsed) || parsed < 0.0) {
            return false;
        }
        value = parsed;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

HWND NewStatic(HWND parent, HINSTANCE instance, int id, const wchar_t* text, DWORD extraStyle) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewEdit(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewCombo(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(0, L"COMBOBOX", nullptr,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewButton(HWND parent, HINSTANCE instance, int id, const wchar_t* text) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewList(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(0, WC_LISTVIEWW, L"",
                           WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | WS_BORDER |
                               LVS_SHOWSELALWAYS,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

void FillLevelCombo(HWND combo, int maxLevel) {
    for (int level = 1; level <= maxLevel; ++level) {
        const std::wstring text = std::to_wstring(level) + L" 级";
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
}

} // namespace

const wchar_t* SettingsPage::ClassName() const {
    return kClassName;
}

bool SettingsPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    m_title = NewStatic(parent, instance, kIdTitle, L"薪酬设置", SS_LEFT | SS_CENTERIMAGE);
    m_desc = NewStatic(parent, instance, kIdDesc,
                       L"修改后从下一次结算起生效；历史月份已生成的薪酬不受影响。",
                       SS_LEFT | SS_CENTERIMAGE);

    // ---- 薪酬等级区 ----
    m_salaryList = NewList(parent, instance, kIdSalaryList);
    m_salaryHint = NewStatic(parent, instance, kIdSalaryHint, L"选中左侧行可载入编辑区。",
                             SS_LEFT | SS_CENTERIMAGE);
    m_salaryLevelLabel = NewStatic(parent, instance, kIdSalaryLevelLabel, L"级别：",
                                   SS_LEFT | SS_CENTERIMAGE);
    m_salaryLevelCombo = NewCombo(parent, instance, kIdSalaryLevelCombo);
    m_salaryAmountLabel = NewStatic(parent, instance, kIdSalaryAmountLabel, L"金额（元）：",
                                    SS_LEFT | SS_CENTERIMAGE);
    m_salaryAmountEdit = NewEdit(parent, instance, kIdSalaryAmountEdit);
    m_salarySave = NewButton(parent, instance, kIdSalarySave, L"保存薪酬等级");

    // ---- 出勤奖励等级区 ----
    m_bonusList = NewList(parent, instance, kIdBonusList);
    m_bonusHint = NewStatic(parent, instance, kIdBonusHint, L"选中左侧行可载入编辑区。",
                            SS_LEFT | SS_CENTERIMAGE);
    m_bonusLevelLabel = NewStatic(parent, instance, kIdBonusLevelLabel, L"等级：",
                                  SS_LEFT | SS_CENTERIMAGE);
    m_bonusLevelCombo = NewCombo(parent, instance, kIdBonusLevelCombo);
    m_bonusAmountLabel = NewStatic(parent, instance, kIdBonusAmountLabel, L"金额（元）：",
                                   SS_LEFT | SS_CENTERIMAGE);
    m_bonusAmountEdit = NewEdit(parent, instance, kIdBonusAmountEdit);
    m_bonusSave = NewButton(parent, instance, kIdBonusSave, L"保存奖励等级");

    if (m_title == nullptr || m_desc == nullptr || m_salaryList == nullptr ||
        m_salaryHint == nullptr || m_salaryLevelLabel == nullptr ||
        m_salaryLevelCombo == nullptr || m_salaryAmountLabel == nullptr ||
        m_salaryAmountEdit == nullptr || m_salarySave == nullptr || m_bonusList == nullptr ||
        m_bonusHint == nullptr || m_bonusLevelLabel == nullptr || m_bonusLevelCombo == nullptr ||
        m_bonusAmountLabel == nullptr || m_bonusAmountEdit == nullptr || m_bonusSave == nullptr) {
        return false;
    }

    InitReportListView(m_salaryList);
    AddListViewColumn(m_salaryList, 0, L"级别", kListColumn0WidthDip, dpi());
    AddListViewColumn(m_salaryList, 1, L"月基本工资（元）", 200, dpi());

    InitReportListView(m_bonusList);
    AddListViewColumn(m_bonusList, 0, L"等级", kListColumn0WidthDip, dpi());
    AddListViewColumn(m_bonusList, 1, L"奖励金额（元）", 200, dpi());

    FillLevelCombo(m_salaryLevelCombo, kSalaryLevelCount);
    FillLevelCombo(m_bonusLevelCombo, kBonusLevelCount);

    HWND controls[] = {m_title,        m_desc,          m_salaryList,       m_salaryHint,
                       m_salaryLevelLabel, m_salaryLevelCombo, m_salaryAmountLabel,
                       m_salaryAmountEdit, m_salarySave, m_bonusList,      m_bonusHint,
                       m_bonusLevelLabel,  m_bonusLevelCombo,  m_bonusAmountLabel,
                       m_bonusAmountEdit,  m_bonusSave};
    for (HWND control : controls) {
        ApplyFont(control);
    }

    ApplyRoleState();
    return true;
}

int SettingsPage::SectionListWidth(int sectionWidth) const {
    int listWidth = (sectionWidth * 55) / 100;
    const int maxWidth = Dip(480);
    if (listWidth > maxWidth) {
        listWidth = maxWidth;
    }
    return listWidth;
}

void SettingsPage::PlaceSection(HWND list, HWND hint, HWND levelLabel, HWND levelCombo,
                                HWND amountLabel, HWND amountEdit, HWND saveButton,
                                int x, int y, int w, int h) {
    auto place = [](HWND control, int cx, int cy, int cw, int ch) {
        if (control != nullptr) {
            MoveWindow(control, cx, cy, cw > 0 ? cw : 0, ch > 0 ? ch : 0, TRUE);
        }
    };

    const int listWidth = SectionListWidth(w);
    place(list, x, y, listWidth, h);

    const int panelX = x + listWidth + Dip(16);
    int panelWidth = x + w - panelX;
    if (panelWidth < 0) {
        panelWidth = 0;
    }
    place(hint, panelX, y, panelWidth, Dip(20));

    const int row1 = y + Dip(28);
    place(levelLabel, panelX, row1, Dip(56), Dip(26));
    place(levelCombo, panelX + Dip(56), row1, Dip(96), Dip(300));

    const int row2 = y + Dip(62);
    place(amountLabel, panelX, row2, Dip(84), Dip(26));
    place(amountEdit, panelX + Dip(84), row2, Dip(130), Dip(26));

    const int row3 = y + Dip(96);
    place(saveButton, panelX + Dip(84), row3, Dip(132), Dip(30));
}

void SettingsPage::OnLayout(const RECT& client) {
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

    const int sectionTop = Dip(kSectionTopDip);
    const int bottomMargin = Dip(kBottomMarginDip);
    const int gap = Dip(kSectionGapDip);
    int innerHeight = height - sectionTop - bottomMargin;
    if (innerHeight < 0) {
        innerHeight = 0;
    }
    int salaryHeight = ((innerHeight - gap) * 62) / 100;
    if (salaryHeight < 0) {
        salaryHeight = 0;
    }
    int bonusHeight = innerHeight - gap - salaryHeight;
    if (bonusHeight < 0) {
        bonusHeight = 0;
    }

    PlaceSection(m_salaryList, m_salaryHint, m_salaryLevelLabel, m_salaryLevelCombo,
                 m_salaryAmountLabel, m_salaryAmountEdit, m_salarySave, margin, sectionTop,
                 contentW, salaryHeight);
    const int bonusTop = sectionTop + salaryHeight + gap;
    PlaceSection(m_bonusList, m_bonusHint, m_bonusLevelLabel, m_bonusLevelCombo,
                 m_bonusAmountLabel, m_bonusAmountEdit, m_bonusSave, margin, bonusTop, contentW,
                 bonusHeight);

    // 金额列占满剩余宽度
    const int listWidth = SectionListWidth(contentW);
    const int amountWidth = listWidth - Dip(kListColumn0WidthDip) - Dip(4);
    const int minAmountWidth = Dip(120);
    if (m_salaryList != nullptr) {
        ListView_SetColumnWidth(m_salaryList, 1, amountWidth > minAmountWidth ? amountWidth : minAmountWidth);
    }
    if (m_bonusList != nullptr) {
        ListView_SetColumnWidth(m_bonusList, 1, amountWidth > minAmountWidth ? amountWidth : minAmountWidth);
    }
}

void SettingsPage::OnRefresh() {
    ApplyRoleState();
    ReloadLevels();

    // 编辑区尚未填入金额时（如首次进入页面），按当前下拉选择载入表中的金额；
    // 已有内容（用户正在编辑或已载入）则保留，避免覆盖输入。
    int salarySelection = static_cast<int>(SendMessageW(m_salaryLevelCombo, CB_GETCURSEL, 0, 0));
    if (salarySelection < 0) {
        salarySelection = 0;
        SendMessageW(m_salaryLevelCombo, CB_SETCURSEL, 0, 0);
    }
    if (GetWindowTextLengthW(m_salaryAmountEdit) == 0) {
        LoadSalaryEditorFromLevel(salarySelection + 1);
    }

    int bonusSelection = static_cast<int>(SendMessageW(m_bonusLevelCombo, CB_GETCURSEL, 0, 0));
    if (bonusSelection < 0) {
        bonusSelection = 0;
        SendMessageW(m_bonusLevelCombo, CB_SETCURSEL, 0, 0);
    }
    if (GetWindowTextLengthW(m_bonusAmountEdit) == 0) {
        LoadBonusEditorFromLevel(bonusSelection + 1);
    }
}

void SettingsPage::OnRoleChanged() {
    ApplyRoleState();
}

void SettingsPage::ApplyRoleState() {
    const BOOL editable = (role() == UserRole::Admin) ? TRUE : FALSE;
    EnableWindow(m_salaryLevelCombo, editable);
    EnableWindow(m_salaryAmountEdit, editable);
    EnableWindow(m_salarySave, editable);
    EnableWindow(m_bonusLevelCombo, editable);
    EnableWindow(m_bonusAmountEdit, editable);
    EnableWindow(m_bonusSave, editable);

    const wchar_t* hint = editable ? L"选中左侧行可载入下方编辑区。"
                                   : L"当前角色为只读，仅管理员可修改。";
    if (m_salaryHint != nullptr) {
        SetWindowTextW(m_salaryHint, hint);
    }
    if (m_bonusHint != nullptr) {
        SetWindowTextW(m_bonusHint, hint);
    }
}

void SettingsPage::ReloadLevels() {
    app::SettingsService service(db());

    // ---- 薪酬等级表 ----
    std::string error;
    std::vector<core::SalaryLevel> salaryLevels = service.listSalaryLevels(error);
    if (!error.empty()) {
        ShowError("读取薪酬等级表失败：" + error);
    } else {
        m_salaryLevels = std::move(salaryLevels);
    }
    if (m_salaryList != nullptr) {
        SendMessageW(m_salaryList, WM_SETREDRAW, FALSE, 0);
        ClearListView(m_salaryList);
        for (const core::SalaryLevel& item : m_salaryLevels) {
            AppendListViewRow(m_salaryList,
                              {std::to_wstring(item.level),
                               Utf8ToWide(core::formatMoney(item.amount))},
                              0);
        }
        SendMessageW(m_salaryList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(m_salaryList, nullptr, TRUE);
    }

    // ---- 出勤奖励等级表 ----
    error.clear();
    std::vector<core::BonusLevel> bonusLevels = service.listBonusLevels(error);
    if (!error.empty()) {
        ShowError("读取奖励等级表失败：" + error);
    } else {
        m_bonusLevels = std::move(bonusLevels);
    }
    if (m_bonusList != nullptr) {
        SendMessageW(m_bonusList, WM_SETREDRAW, FALSE, 0);
        ClearListView(m_bonusList);
        for (const core::BonusLevel& item : m_bonusLevels) {
            AppendListViewRow(m_bonusList,
                              {std::to_wstring(item.level),
                               Utf8ToWide(core::formatMoney(item.amount))},
                              0);
        }
        SendMessageW(m_bonusList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(m_bonusList, nullptr, TRUE);
    }
}

void SettingsPage::LoadSalaryEditorFromLevel(int level) {
    if (level >= 1 && level <= kSalaryLevelCount) {
        SendMessageW(m_salaryLevelCombo, CB_SETCURSEL, static_cast<WPARAM>(level - 1), 0);
    }
    for (const core::SalaryLevel& item : m_salaryLevels) {
        if (item.level == level) {
            SetControlTextUtf8(m_salaryAmountEdit, core::formatMoney(item.amount));
            return;
        }
    }
}

void SettingsPage::LoadBonusEditorFromLevel(int level) {
    if (level >= 1 && level <= kBonusLevelCount) {
        SendMessageW(m_bonusLevelCombo, CB_SETCURSEL, static_cast<WPARAM>(level - 1), 0);
    }
    for (const core::BonusLevel& item : m_bonusLevels) {
        if (item.level == level) {
            SetControlTextUtf8(m_bonusAmountEdit, core::formatMoney(item.amount));
            return;
        }
    }
}

void SettingsPage::SaveSalaryLevel() {
    if (role() != UserRole::Admin) {
        ShowError("仅管理员可以修改薪酬等级");
        return;
    }
    const int selected = static_cast<int>(SendMessageW(m_salaryLevelCombo, CB_GETCURSEL, 0, 0));
    if (selected < 0 || selected >= kSalaryLevelCount) {
        ShowError("请选择要修改的薪酬级别（1–10）");
        return;
    }
    const int level = selected + 1;

    double amount = 0.0;
    if (!ParseAmount(GetControlTextUtf8(m_salaryAmountEdit), amount)) {
        ShowError("金额格式不正确，请输入非负金额（最多两位小数）");
        return;
    }

    app::SettingsService service(db());
    const app::ServiceResult result = service.updateSalaryLevel(roleCode(), level, amount);
    if (!result.ok) {
        ShowError(result.message);
        return;
    }

    // 静默刷新，保留编辑区并重新定位到刚保存的级别
    ReloadLevels();
    for (int row = 0; row < static_cast<int>(m_salaryLevels.size()); ++row) {
        if (m_salaryLevels[static_cast<std::size_t>(row)].level == level) {
            SelectListViewRow(m_salaryList, row);
            break;
        }
    }
    LoadSalaryEditorFromLevel(level);
}

void SettingsPage::SaveBonusLevel() {
    if (role() != UserRole::Admin) {
        ShowError("仅管理员可以修改奖励等级");
        return;
    }
    const int selected = static_cast<int>(SendMessageW(m_bonusLevelCombo, CB_GETCURSEL, 0, 0));
    if (selected < 0 || selected >= kBonusLevelCount) {
        ShowError("请选择要修改的奖励等级（1–3）");
        return;
    }
    const int level = selected + 1;

    double amount = 0.0;
    if (!ParseAmount(GetControlTextUtf8(m_bonusAmountEdit), amount)) {
        ShowError("金额格式不正确，请输入非负金额（最多两位小数）");
        return;
    }

    app::SettingsService service(db());
    const app::ServiceResult result = service.updateBonusLevel(roleCode(), level, amount);
    if (!result.ok) {
        ShowError(result.message);
        return;
    }

    // 静默刷新，保留编辑区并重新定位到刚保存的等级
    ReloadLevels();
    for (int row = 0; row < static_cast<int>(m_bonusLevels.size()); ++row) {
        if (m_bonusLevels[static_cast<std::size_t>(row)].level == level) {
            SelectListViewRow(m_bonusList, row);
            break;
        }
    }
    LoadBonusEditorFromLevel(level);
}

bool SettingsPage::OnCommand(int id, int code) {
    if (code == CBN_SELCHANGE) {
        if (id == kIdSalaryLevelCombo) {
            const int selected = static_cast<int>(SendMessageW(m_salaryLevelCombo, CB_GETCURSEL, 0, 0));
            if (selected >= 0) {
                LoadSalaryEditorFromLevel(selected + 1);
            }
            return true;
        }
        if (id == kIdBonusLevelCombo) {
            const int selected = static_cast<int>(SendMessageW(m_bonusLevelCombo, CB_GETCURSEL, 0, 0));
            if (selected >= 0) {
                LoadBonusEditorFromLevel(selected + 1);
            }
            return true;
        }
        return false;
    }

    if (code == BN_CLICKED) {
        if (id == kIdSalarySave) {
            SaveSalaryLevel();
            return true;
        }
        if (id == kIdBonusSave) {
            SaveBonusLevel();
            return true;
        }
    }
    return false;
}

bool SettingsPage::OnNotify(NMHDR* header) {
    if (header == nullptr || header->code != LVN_ITEMCHANGED) {
        return false;
    }
    auto* view = reinterpret_cast<const NMLISTVIEW*>(header);
    if ((view->uChanged & LVIF_STATE) == 0) {
        return false;
    }
    const bool nowSelected = (view->uNewState & LVIS_SELECTED) != 0;
    const bool wasSelected = (view->uOldState & LVIS_SELECTED) != 0;
    if (!nowSelected || wasSelected) {
        return false;
    }

    if (header->idFrom == static_cast<UINT_PTR>(kIdSalaryList)) {
        const int row = GetSelectedListViewRow(m_salaryList);
        if (row >= 0 && row < static_cast<int>(m_salaryLevels.size())) {
            LoadSalaryEditorFromLevel(m_salaryLevels[static_cast<std::size_t>(row)].level);
            return true;
        }
    } else if (header->idFrom == static_cast<UINT_PTR>(kIdBonusList)) {
        const int row = GetSelectedListViewRow(m_bonusList);
        if (row >= 0 && row < static_cast<int>(m_bonusLevels.size())) {
            LoadBonusEditorFromLevel(m_bonusLevels[static_cast<std::size_t>(row)].level);
            return true;
        }
    }
    return false;
}

} // namespace payroll::ui
