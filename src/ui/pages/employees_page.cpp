// PayrollWin32 · 员工档案页面实现
//
// 交互约定：
//   - 左侧列表只读展示（工号/姓名/性别/职位级别/身份证号/状态），选中行即把该员工载入右侧表单（编辑态）；
//   - 「新增」「清空」回到新增态（工号可填）；编辑态工号只读；
//   - 「保存」：新增态调用 EmployeeService::createWithAccount（同时创建员工登录账号：用户名=工号，角色=员工，
//     密码必填 6-64 位且不含空白字符）；编辑态调用 EmployeeService::update（保留原 active/created_at），
//     编辑时密码留空表示不改密码，填写则在校验通过后调用 EmployeeService::resetPassword 重置登录密码；
//   - 「停用/启用」：仅管理员且选中编辑态员工时显示；在职员工调用 EmployeeService::deactivate
//     （有历史置离职保留历史，无历史直接删除），离职员工调用 EmployeeService::setActive(true) 恢复；
//   - 严格角色可见性（只显示角色能操作的控件，不用置灰）：管理员全部显示可用；录入员隐藏「停用/启用」，
//     其余查询/新增/保存/清空正常可用；员工只显示「我的信息」只读详情（按登录账号绑定工号查询）。
#include "pages/employees_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollEmployeesPage";

// 控件 ID（1200–1230）
constexpr int kIdTitle = 1200;        // 页面标题 STATIC
constexpr int kIdDesc = 1201;         // 页面说明 STATIC
constexpr int kIdSearchLabel = 1202;  // 「搜索：」STATIC
constexpr int kIdSearchEdit = 1203;   // 搜索关键字 EDIT（工号/姓名）
constexpr int kIdFilterLabel = 1204;  // 「状态：」STATIC
constexpr int kIdFilterCombo = 1205;  // 状态筛选 COMBOBOX（全部/在职/离职）
constexpr int kIdLevelLabel = 1206;   // 「级别：」STATIC
constexpr int kIdLevelCombo = 1207;   // 级别筛选 COMBOBOX（全部级别/1级…10级）
constexpr int kIdBtnQuery = 1208;     // 「查询」按钮
constexpr int kIdBtnNew = 1209;       // 「新增」按钮
constexpr int kIdBtnSave = 1210;      // 「保存」按钮
constexpr int kIdBtnToggle = 1211;    // 「停用/启用」按钮
constexpr int kIdBtnClear = 1212;     // 「清空」按钮
constexpr int kIdList = 1213;         // 员工列表 LISTVIEW
constexpr int kIdGroup = 1214;        // 表单分组框「员工信息」
constexpr int kIdIdLabel = 1215;      // 「工号：」STATIC
constexpr int kIdIdEdit = 1216;       // 工号 EDIT（编辑态只读）
constexpr int kIdIdCardLabel = 1217;  // 「身份证号：」STATIC
constexpr int kIdIdCardEdit = 1218;   // 身份证号 EDIT
constexpr int kIdNameLabel = 1219;    // 「姓名：」STATIC
constexpr int kIdNameEdit = 1220;     // 姓名 EDIT
constexpr int kIdGenderLabel = 1221;  // 「性别：」STATIC
constexpr int kIdGenderCombo = 1222;  // 性别 COMBOBOX（男/女/其他）
constexpr int kIdLevelFieldLabel = 1223; // 「职位级别：」STATIC
constexpr int kIdLevelFieldCombo = 1224; // 职位级别 COMBOBOX（1级…10级）
constexpr int kIdStatusTitle = 1225;  // 「状态：」STATIC
constexpr int kIdStatusValue = 1226;  // 状态值 STATIC（新增员工/在职/离职）
constexpr int kIdHint = 1227;         // 表单区说明 STATIC
constexpr int kIdPasswordLabel = 1228; // 「登录密码：」STATIC
constexpr int kIdPasswordEdit = 1229;  // 登录密码 EDIT（ES_PASSWORD）
constexpr int kIdReadonlyInfo = 1230;  // 员工角色只读详情 STATIC（我的信息）

// 布局尺寸（DIP）
constexpr int kMarginDip = 14;
constexpr int kTopDip = 10;
constexpr int kTopRowHeightDip = 26;
constexpr int kTitleWidthDip = 80;
constexpr int kRowTop1Dip = 42;
constexpr int kRowTop2Dip = 72;
constexpr int kRowHeightDip = 26;
constexpr int kComboDropFilterDip = 160;
constexpr int kComboDropLevelDip = 320;
constexpr int kFormWidthDip = 280;
constexpr int kFormGapDip = 12;
constexpr int kListTopGapDip = 8;
constexpr int kFormPadDip = 12;
constexpr int kFormLabelWidthDip = 80;
constexpr int kFormHeaderDip = 26;
constexpr int kFormRowStepDip = 34;
constexpr int kFormFieldHeightDip = 26;
constexpr int kFormMinHeightDip = 200;
constexpr int kHintGapDip = 6;
constexpr int kHintBottomGapDip = 10;
// 列表列：工号 84 + 姓名 84 + 性别 50 + 职位级别 78 + 状态 56 = 352，身份证号列按剩余宽度自适应
constexpr int kListFixedColumnsDip = 352;
constexpr int kListIdCardMinWidthDip = 140;
constexpr int kListIdCardColumn = 4;

HWND CreateChild(HWND parent, const wchar_t* className, const wchar_t* text, DWORD style,
                 DWORD exStyle, int id) {
    return CreateWindowExW(exStyle, className, text, style, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

HWND MakeStatic(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0, id);
}

HWND MakeEdit(HWND parent, int id) {
    return CreateChild(parent, L"EDIT", L"",
                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, id);
}

HWND MakeButton(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, id);
}

HWND MakeCombo(HWND parent, int id) {
    return CreateChild(parent, L"COMBOBOX", nullptr,
                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, id);
}

HWND MakeGroup(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 0, id);
}

HWND MakeList(HWND parent, int id) {
    return CreateChild(parent, WC_LISTVIEWW, L"",
                       WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | WS_BORDER, 0, id);
}

std::string trimText(const std::string& text) {
    const char* const whitespace = " \t\r\n";
    const std::size_t begin = text.find_first_not_of(whitespace);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find_last_not_of(whitespace);
    return text.substr(begin, end - begin + 1);
}

void AddComboText(HWND combo, const wchar_t* text) {
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}

int ComboSelection(HWND combo) {
    const LRESULT selected = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (selected == CB_ERR) {
        return -1;
    }
    return static_cast<int>(selected);
}

} // namespace

const wchar_t* EmployeesPage::ClassName() const {
    return kClassName;
}

bool EmployeesPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }

    m_title = MakeStatic(parent, kIdTitle, L"员工档案");
    m_desc = MakeStatic(parent, kIdDesc, L"维护员工基本信息，支持按工号/姓名搜索，按在职状态与职位级别筛选");

    m_lblSearch = MakeStatic(parent, kIdSearchLabel, L"搜索：");
    m_editSearch = MakeEdit(parent, kIdSearchEdit);
    m_lblFilter = MakeStatic(parent, kIdFilterLabel, L"状态：");
    m_comboFilter = MakeCombo(parent, kIdFilterCombo);
    m_lblLevel = MakeStatic(parent, kIdLevelLabel, L"级别：");
    m_comboLevel = MakeCombo(parent, kIdLevelCombo);

    m_btnQuery = MakeButton(parent, kIdBtnQuery, L"查询");
    m_btnNew = MakeButton(parent, kIdBtnNew, L"新增");
    m_btnSave = MakeButton(parent, kIdBtnSave, L"保存");
    m_btnToggle = MakeButton(parent, kIdBtnToggle, L"停用/启用");
    m_btnClear = MakeButton(parent, kIdBtnClear, L"清空");

    m_list = MakeList(parent, kIdList);

    m_group = MakeGroup(parent, kIdGroup, L"员工信息");
    m_lblId = MakeStatic(parent, kIdIdLabel, L"工号：");
    m_editId = MakeEdit(parent, kIdIdEdit);
    m_lblIdCard = MakeStatic(parent, kIdIdCardLabel, L"身份证号：");
    m_editIdCard = MakeEdit(parent, kIdIdCardEdit);
    m_lblName = MakeStatic(parent, kIdNameLabel, L"姓名：");
    m_editName = MakeEdit(parent, kIdNameEdit);
    m_lblGender = MakeStatic(parent, kIdGenderLabel, L"性别：");
    m_comboGender = MakeCombo(parent, kIdGenderCombo);
    m_lblLevelField = MakeStatic(parent, kIdLevelFieldLabel, L"职位级别：");
    m_comboLevelField = MakeCombo(parent, kIdLevelFieldCombo);
    m_lblStatusTitle = MakeStatic(parent, kIdStatusTitle, L"状态：");
    m_lblStatus = MakeStatic(parent, kIdStatusValue, L"新增员工");
    m_lblPassword = MakeStatic(parent, kIdPasswordLabel, L"登录密码：");
    m_editPassword = CreateChild(parent, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD,
                                 WS_EX_CLIENTEDGE, kIdPasswordEdit);
    m_lblHint = CreateChild(parent, L"STATIC",
                            L"说明：\n"
                            L"· 选中列表行可查看或编辑员工信息；工号编辑时不可修改。\n"
                            L"· 新增须填登录密码（6-64 位，不含空白）；账号：用户名=工号，角色=员工。\n"
                            L"· 编辑时密码留空即不修改；填写则重置该员工登录密码。\n"
                            L"· 停用：有历史则置离职并保留历史，否则直接删除；仅管理员可停用/启用。",
                            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, kIdHint);
    // 员工角色只读详情（初始隐藏，员工角色时显示并占据页面客户区）
    m_readonlyInfo = CreateChild(parent, L"STATIC", L"", WS_CHILD | SS_LEFT, 0, kIdReadonlyInfo);

    if (m_title == nullptr || m_desc == nullptr || m_lblSearch == nullptr || m_editSearch == nullptr ||
        m_lblFilter == nullptr || m_comboFilter == nullptr || m_lblLevel == nullptr ||
        m_comboLevel == nullptr || m_btnQuery == nullptr || m_btnNew == nullptr ||
        m_btnSave == nullptr || m_btnToggle == nullptr || m_btnClear == nullptr || m_list == nullptr ||
        m_group == nullptr || m_lblId == nullptr || m_editId == nullptr || m_lblIdCard == nullptr ||
        m_editIdCard == nullptr || m_lblName == nullptr || m_editName == nullptr ||
        m_lblGender == nullptr || m_comboGender == nullptr || m_lblLevelField == nullptr ||
        m_comboLevelField == nullptr || m_lblStatusTitle == nullptr || m_lblStatus == nullptr ||
        m_lblPassword == nullptr || m_editPassword == nullptr || m_lblHint == nullptr ||
        m_readonlyInfo == nullptr) {
        return false;
    }

    HWND controls[] = {
        m_title, m_desc, m_lblSearch, m_editSearch, m_lblFilter, m_comboFilter, m_lblLevel,
        m_comboLevel, m_btnQuery, m_btnNew, m_btnSave, m_btnToggle, m_btnClear, m_list, m_group,
        m_lblId, m_editId, m_lblIdCard, m_editIdCard, m_lblName, m_editName, m_lblGender,
        m_comboGender, m_lblLevelField, m_comboLevelField, m_lblStatusTitle, m_lblStatus,
        m_lblPassword, m_editPassword, m_lblHint, m_readonlyInfo,
    };
    for (HWND control : controls) {
        ApplyFont(control);
    }

    // 下拉项：状态筛选（0 全部 / 1 在职 / 2 离职）
    AddComboText(m_comboFilter, L"全部");
    AddComboText(m_comboFilter, L"在职");
    AddComboText(m_comboFilter, L"离职");
    SendMessageW(m_comboFilter, CB_SETCURSEL, 0, 0);

    // 级别筛选（0 全部级别 / 1..10）
    AddComboText(m_comboLevel, L"全部级别");
    // 职位级别表单（index 0..9 对应级别 1..10）
    for (int level = 1; level <= 10; ++level) {
        const std::wstring text = std::to_wstring(level) + L"级";
        AddComboText(m_comboLevel, text.c_str());
        AddComboText(m_comboLevelField, text.c_str());
    }
    SendMessageW(m_comboLevel, CB_SETCURSEL, 0, 0);
    SendMessageW(m_comboLevelField, CB_SETCURSEL, 0, 0);

    // 性别（0 男 / 1 女 / 2 其他）
    AddComboText(m_comboGender, L"男");
    AddComboText(m_comboGender, L"女");
    AddComboText(m_comboGender, L"其他");
    SendMessageW(m_comboGender, CB_SETCURSEL, 0, 0);

    // 列表
    InitReportListView(m_list);
    AddListViewColumn(m_list, 0, L"工号", 84, dpi());
    AddListViewColumn(m_list, 1, L"姓名", 84, dpi());
    AddListViewColumn(m_list, 2, L"性别", 50, dpi());
    AddListViewColumn(m_list, 3, L"职位级别", 78, dpi());
    AddListViewColumn(m_list, 4, L"身份证号", 140, dpi());
    AddListViewColumn(m_list, 5, L"状态", 56, dpi());

    ResetToNew(false);
    ApplyRoleVisibility();
    if (role() == UserRole::Employee) {
        RefreshReadonlyInfo();
    }
    return true;
}

void EmployeesPage::OnLayout(const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0 || m_title == nullptr || m_list == nullptr) {
        return;
    }

    const int margin = Dip(kMarginDip);

    // 员工角色：只布局「我的信息」只读详情，其余控件均隐藏
    if (role() == UserRole::Employee) {
        if (m_readonlyInfo != nullptr) {
            int infoW = width - 2 * margin;
            if (infoW < 0) {
                infoW = 0;
            }
            int infoH = height - 2 * margin;
            if (infoH < 0) {
                infoH = 0;
            }
            MoveWindow(m_readonlyInfo, margin, margin, infoW, infoH, TRUE);
        }
        return;
    }

    int contentW = width - 2 * margin;
    if (contentW < 0) {
        contentW = 0;
    }

    // 顶部标题 + 说明（同一行）
    const int topY = Dip(kTopDip);
    const int topH = Dip(kTopRowHeightDip);
    const int titleW = Dip(kTitleWidthDip);
    MoveWindow(m_title, margin, topY, titleW, topH, TRUE);
    int descW = contentW - titleW;
    if (descW < 0) {
        descW = 0;
    }
    MoveWindow(m_desc, margin + titleW, topY, descW, topH, TRUE);

    // 第一行工具条：搜索 / 状态 / 级别 / 查询
    const int rowTop1 = Dip(kRowTop1Dip);
    const int rowTop2 = Dip(kRowTop2Dip);
    const int rowH = Dip(kRowHeightDip);
    const int gapS = Dip(4);
    const int gapM = Dip(10);
    int x = margin;
    MoveWindow(m_lblSearch, x, rowTop1, Dip(40), rowH, TRUE);
    x += Dip(40) + gapS;
    MoveWindow(m_editSearch, x, rowTop1, Dip(150), rowH, TRUE);
    x += Dip(150) + gapM;
    MoveWindow(m_lblFilter, x, rowTop1, Dip(40), rowH, TRUE);
    x += Dip(40) + gapS;
    MoveWindow(m_comboFilter, x, rowTop1, Dip(78), Dip(kComboDropFilterDip), TRUE);
    x += Dip(78) + gapM;
    MoveWindow(m_lblLevel, x, rowTop1, Dip(40), rowH, TRUE);
    x += Dip(40) + gapS;
    MoveWindow(m_comboLevel, x, rowTop1, Dip(96), Dip(kComboDropLevelDip), TRUE);
    x += Dip(96) + gapM;
    MoveWindow(m_btnQuery, x, rowTop1, Dip(64), rowH, TRUE);

    // 第二行工具条：新增 / 保存 / （停用启用：仅管理员且可用时占位） / 清空
    x = margin;
    const int gapB = Dip(8);
    MoveWindow(m_btnNew, x, rowTop2, Dip(64), rowH, TRUE);
    x += Dip(64) + gapB;
    MoveWindow(m_btnSave, x, rowTop2, Dip(64), rowH, TRUE);
    x += Dip(64) + gapB;
    const bool toggleShown = m_btnToggle != nullptr &&
                             (GetWindowLongPtrW(m_btnToggle, GWL_STYLE) & WS_VISIBLE) != 0;
    if (toggleShown) {
        MoveWindow(m_btnToggle, x, rowTop2, Dip(88), rowH, TRUE);
        x += Dip(88) + gapB;
    }
    MoveWindow(m_btnClear, x, rowTop2, Dip(64), rowH, TRUE);

    // 右侧表单（宽 280 DIP，固定贴右）
    const int formW = Dip(kFormWidthDip);
    int formLeft = width - margin - formW;
    if (formLeft < margin) {
        formLeft = margin;
    }
    const int formTop = rowTop1;
    int formBottom = height - margin;
    const int formMinBottom = formTop + Dip(kFormMinHeightDip);
    if (formBottom < formMinBottom) {
        formBottom = formMinBottom;
    }

    // 左侧列表：占据剩余宽度
    const int listTop = rowTop2 + rowH + Dip(kListTopGapDip);
    int leftW = formLeft - margin - Dip(kFormGapDip);
    if (leftW < 0) {
        leftW = 0;
    }
    int listH = height - margin - listTop;
    if (listH < 0) {
        listH = 0;
    }
    MoveWindow(m_list, margin, listTop, leftW, listH, TRUE);
    // 身份证号列自适应剩余宽度（其余 5 列固定 352 DIP，至少保留 140 DIP）
    int idCardW = leftW - Dip(kListFixedColumnsDip) - Dip(4);
    if (idCardW < Dip(kListIdCardMinWidthDip)) {
        idCardW = Dip(kListIdCardMinWidthDip);
    }
    (void)ListView_SetColumnWidth(m_list, kListIdCardColumn, idCardW);

    // 表单分组框与内部控件（员工表单）
    MoveWindow(m_group, formLeft, formTop, formW, formBottom - formTop, TRUE);

    const int pad = Dip(kFormPadDip);
    const int labelW = Dip(kFormLabelWidthDip);
    const int labelX = formLeft + pad;
    const int fieldX = labelX + labelW;
    int fieldW = formW - 2 * pad - labelW;
    if (fieldW < 0) {
        fieldW = 0;
    }
    const int fieldH = Dip(kFormFieldHeightDip);
    const int rowStep = Dip(kFormRowStepDip);
    int y = formTop + Dip(kFormHeaderDip);

    // 表单行：工号 / 身份证号 / 姓名 / 性别 / 职位级别 / 状态 / 登录密码（共 7 行）
    HWND labels[] = {m_lblId,      m_lblIdCard,  m_lblName,          m_lblGender,
                     m_lblLevelField, m_lblStatusTitle, m_lblPassword};
    HWND fields[] = {m_editId,     m_editIdCard, m_editName,         m_comboGender,
                     m_comboLevelField, m_lblStatus, m_editPassword};
    const int rowCount = static_cast<int>(sizeof(labels) / sizeof(labels[0]));
    for (int i = 0; i < rowCount; ++i) {
        MoveWindow(labels[i], labelX, y, labelW, fieldH, TRUE);
        int dropH = fieldH;
        if (fields[i] == m_comboGender) {
            dropH = Dip(kComboDropFilterDip);
        } else if (fields[i] == m_comboLevelField) {
            dropH = Dip(kComboDropLevelDip);
        }
        MoveWindow(fields[i], fieldX, y, fieldW, dropH, TRUE);
        y += rowStep;
    }

    // 说明文字：位于表单行下方，占据剩余高度
    const int hintTop = y + Dip(kHintGapDip);
    int hintH = formBottom - Dip(kHintBottomGapDip) - hintTop;
    if (hintH < 0) {
        hintH = 0;
    }
    int hintW = formW - 2 * pad;
    if (hintW < 0) {
        hintW = 0;
    }
    MoveWindow(m_lblHint, labelX, hintTop, hintW, hintH, TRUE);
}

void EmployeesPage::OnRefresh() {
    ApplyRoleVisibility();
    if (role() == UserRole::Employee) {
        // 员工角色：只刷新只读详情（ApplyRoleVisibility 内已刷新），不触碰隐藏控件与列表
        return;
    }
    ReloadList(true);
}

void EmployeesPage::OnRoleChanged() {
    ApplyRoleVisibility();
}

bool EmployeesPage::IsEditableRole() const {
    return role() == UserRole::Admin || role() == UserRole::Clerk;
}

bool EmployeesPage::IsAdminRole() const {
    return role() == UserRole::Admin;
}

void EmployeesPage::RelayoutPage() {
    HWND page = Handle();
    if (page == nullptr) {
        return;
    }
    RECT rc{};
    if (GetClientRect(page, &rc)) {
        OnLayout(rc);
    }
}

void EmployeesPage::RefreshReadonlyInfo() {
    if (m_readonlyInfo == nullptr) {
        return;
    }
    if (employeeId().empty()) {
        SetControlTextUtf8(m_readonlyInfo, "未找到当前账号绑定的员工信息。");
        return;
    }
    std::string error;
    app::EmployeeService service(db());
    const std::optional<core::Employee> employee = service.findById(employeeId(), error);
    if (!error.empty()) {
        SetControlTextUtf8(m_readonlyInfo, "读取员工信息失败：" + error);
        return;
    }
    if (!employee.has_value()) {
        SetControlTextUtf8(m_readonlyInfo, "未找到当前账号绑定的员工信息。");
        return;
    }
    const core::Employee& item = *employee;
    std::string text = "我的信息\n\n";
    text += "工号：" + item.id + "\n";
    text += "姓名：" + item.name + "\n";
    text += std::string("性别：") + core::genderToText(item.gender) + "\n";
    text += "职位级别：" + std::to_string(item.position_level) + " 级\n";
    text += "身份证号：" + item.id_card + "\n";
    text += std::string("在职状态：") + (item.active ? "在职" : "离职");
    SetControlTextUtf8(m_readonlyInfo, text);
}

void EmployeesPage::ApplyRoleVisibility() {
    if (m_btnNew == nullptr || m_readonlyInfo == nullptr) {
        return;
    }

    HWND sharedControls[] = {
        m_lblSearch, m_editSearch, m_lblFilter, m_comboFilter, m_lblLevel, m_comboLevel,
        m_btnQuery, m_btnNew, m_btnSave, m_btnClear, m_list, m_group,
        m_lblId, m_editId, m_lblIdCard, m_editIdCard, m_lblName, m_editName, m_lblGender,
        m_comboGender, m_lblLevelField, m_comboLevelField, m_lblStatusTitle, m_lblStatus,
        m_lblPassword, m_editPassword, m_lblHint,
    };

    if (role() == UserRole::Employee) {
        // 员工角色：仅显示只读详情，其余控件全部隐藏（不使用 EnableWindow，避免出现灰控件）
        ShowWindow(m_title, SW_HIDE);
        ShowWindow(m_desc, SW_HIDE);
        for (HWND control : sharedControls) {
            if (control != nullptr) {
                ShowWindow(control, SW_HIDE);
            }
        }
        ShowWindow(m_btnToggle, SW_HIDE);
        ShowWindow(m_readonlyInfo, SW_SHOW);
        RefreshReadonlyInfo();
        RelayoutPage();
        return;
    }

    // 管理员 / 录入员：隐藏只读详情，恢复显示档案维护控件
    ShowWindow(m_readonlyInfo, SW_HIDE);
    ShowWindow(m_title, SW_SHOW);
    ShowWindow(m_desc, SW_SHOW);
    for (HWND control : sharedControls) {
        if (control != nullptr) {
            ShowWindow(control, SW_SHOW);
        }
    }
    // 编辑态工号只读（编辑语义，与角色无关）
    SendMessageW(m_editId, EM_SETREADONLY, (m_mode == Mode::Edit) ? TRUE : FALSE, 0);
    // 「停用/启用」仅管理员且编辑态选中员工时显示
    UpdateToggleButton();
    RelayoutPage();
}

void EmployeesPage::UpdateToggleButton() {
    if (m_btnToggle == nullptr) {
        return;
    }
    const bool hasSelection = m_mode == Mode::Edit && m_selectedIndex >= 0 &&
                              m_selectedIndex < static_cast<int>(m_items.size());
    if (IsAdminRole() && hasSelection) {
        const core::Employee& employee = m_items[static_cast<std::size_t>(m_selectedIndex)];
        SetWindowTextW(m_btnToggle, employee.active ? L"停用" : L"启用");
        ShowWindow(m_btnToggle, SW_SHOW);
    } else {
        SetWindowTextW(m_btnToggle, L"停用/启用");
        ShowWindow(m_btnToggle, SW_HIDE);
    }
}

void EmployeesPage::ResetToNew(bool focusId) {
    if (m_list == nullptr) {
        return;
    }
    m_mode = Mode::New;
    m_selectedIndex = -1;
    m_editingEmployee = core::Employee{};

    m_populating = true;
    SelectListViewRow(m_list, -1);
    m_populating = false;

    SetControlTextUtf8(m_editId, "");
    SetControlTextUtf8(m_editIdCard, "");
    SetControlTextUtf8(m_editName, "");
    SendMessageW(m_comboGender, CB_SETCURSEL, 0, 0);
    SendMessageW(m_comboLevelField, CB_SETCURSEL, 0, 0);
    SetControlTextUtf8(m_lblStatus, "新增员工");
    SetControlTextUtf8(m_editPassword, "");

    ApplyRoleVisibility();
    if (focusId && IsEditableRole()) {
        SetFocus(m_editId);
    }
}

void EmployeesPage::LoadEmployeeIntoForm(int row) {
    if (row < 0 || row >= static_cast<int>(m_items.size())) {
        return;
    }
    const core::Employee& employee = m_items[static_cast<std::size_t>(row)];
    m_mode = Mode::Edit;
    m_selectedIndex = row;
    m_editingEmployee = employee;

    SetControlTextUtf8(m_editId, employee.id);
    SetControlTextUtf8(m_editIdCard, employee.id_card);
    SetControlTextUtf8(m_editName, employee.name);

    int genderIndex = 0;
    switch (employee.gender) {
    case core::Gender::Male:
        genderIndex = 0;
        break;
    case core::Gender::Female:
        genderIndex = 1;
        break;
    case core::Gender::Other:
        genderIndex = 2;
        break;
    }
    SendMessageW(m_comboGender, CB_SETCURSEL, static_cast<WPARAM>(genderIndex), 0);

    int levelIndex = employee.position_level - 1;
    if (levelIndex < 0 || levelIndex > 9) {
        levelIndex = 0;
    }
    SendMessageW(m_comboLevelField, CB_SETCURSEL, static_cast<WPARAM>(levelIndex), 0);
    SetControlTextUtf8(m_lblStatus, employee.active ? "在职" : "离职");
    // 编辑态密码框初始为空（留空表示不修改登录密码）
    SetControlTextUtf8(m_editPassword, "");

    ApplyRoleVisibility();
}

void EmployeesPage::ReloadList(bool resetForm) {
    if (m_list == nullptr) {
        return;
    }
    data::EmployeeFilter filter;
    filter.keyword = trimText(GetControlTextUtf8(m_editSearch));

    // 状态筛选：0 全部 / 1 在职 / 2 离职（离职在页面内按 active 过滤）
    const int filterIndex = ComboSelection(m_comboFilter);
    bool onlyInactive = false;
    if (filterIndex == 1) {
        filter.onlyActive = true;
    } else if (filterIndex == 2) {
        onlyInactive = true;
    }

    // 级别筛选：0 全部级别 / 1..10
    const int levelIndex = ComboSelection(m_comboLevel);
    filter.positionLevel = (levelIndex >= 1 && levelIndex <= 10) ? levelIndex : 0;

    std::string error;
    app::EmployeeService service(db());
    std::vector<core::Employee> employees = service.list(filter, error);
    if (!error.empty()) {
        m_items.clear();
        m_populating = true;
        ClearListView(m_list);
        m_populating = false;
        ShowError("查询员工失败：" + error);
        if (resetForm) {
            ResetToNew(false);
        }
        return;
    }

    if (onlyInactive) {
        employees.erase(std::remove_if(employees.begin(), employees.end(),
                                       [](const core::Employee& item) { return item.active; }),
                        employees.end());
    }
    m_items = std::move(employees);

    m_populating = true;
    ClearListView(m_list);
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        const core::Employee& employee = m_items[i];
        std::vector<std::wstring> columns;
        columns.reserve(6);
        columns.push_back(Utf8ToWide(employee.id));
        columns.push_back(Utf8ToWide(employee.name));
        columns.push_back(Utf8ToWide(core::genderToText(employee.gender)));
        columns.push_back(Utf8ToWide(std::to_string(employee.position_level) + "级"));
        columns.push_back(Utf8ToWide(employee.id_card));
        columns.push_back(employee.active ? L"在职" : L"离职");
        (void)AppendListViewRow(m_list, columns, static_cast<LPARAM>(i));
    }
    m_populating = false;

    if (resetForm) {
        ResetToNew(false);
    }
}

bool EmployeesPage::OnCommand(int id, int code) {
    switch (id) {
    case kIdBtnQuery:
        if (code == BN_CLICKED) {
            ReloadList(true);
            return true;
        }
        break;

    case kIdBtnNew:
        if (code == BN_CLICKED) {
            if (!IsEditableRole()) {
                return true;
            }
            const bool dirty = !trimText(GetControlTextUtf8(m_editId)).empty() ||
                               !trimText(GetControlTextUtf8(m_editIdCard)).empty() ||
                               !trimText(GetControlTextUtf8(m_editName)).empty() ||
                               !GetControlTextUtf8(m_editPassword).empty();
            if (m_mode == Mode::New && !dirty) {
                ShowInfo("当前已是新增状态：请在右侧填写员工信息，然后点击「保存」。");
                SetFocus(m_editId);
                return true;
            }
            if (dirty && !Confirm("当前表单内容尚未保存，确定清空并进入新增员工状态吗？")) {
                return true;
            }
            ResetToNew(true);
            return true;
        }
        break;

    case kIdBtnClear:
        if (code == BN_CLICKED) {
            const bool dirty = !trimText(GetControlTextUtf8(m_editId)).empty() ||
                               !trimText(GetControlTextUtf8(m_editIdCard)).empty() ||
                               !trimText(GetControlTextUtf8(m_editName)).empty() ||
                               !GetControlTextUtf8(m_editPassword).empty();
            if (dirty && !Confirm("确定清空当前表单内容吗？")) {
                return true;
            }
            ResetToNew(false);
            return true;
        }
        break;

    case kIdBtnSave:
        if (code == BN_CLICKED) {
            OnSave();
            return true;
        }
        break;

    case kIdBtnToggle:
        if (code == BN_CLICKED) {
            OnToggleActive();
            return true;
        }
        break;

    default:
        break;
    }
    return false;
}

bool EmployeesPage::OnNotify(NMHDR* header) {
    if (header == nullptr || header->hwndFrom != m_list) {
        return false;
    }
    if (header->code != LVN_ITEMCHANGED) {
        return false;
    }
    const auto* view = reinterpret_cast<const NM_LISTVIEW*>(header);
    if ((view->uChanged & LVIF_STATE) == 0) {
        return true;
    }
    const bool nowSelected = (view->uNewState & LVIS_SELECTED) != 0;
    const bool wasSelected = (view->uOldState & LVIS_SELECTED) != 0;
    if (!nowSelected || wasSelected || m_populating) {
        return true;
    }
    const int row = view->iItem;
    if (row < 0 || row >= static_cast<int>(m_items.size())) {
        return true;
    }
    // 避免重复载入同一条记录而覆盖正在编辑的输入
    if (m_mode == Mode::Edit && m_selectedIndex == row) {
        return true;
    }
    LoadEmployeeIntoForm(row);
    return true;
}

void EmployeesPage::OnSave() {
    if (!IsEditableRole()) {
        return;
    }
    const std::string id = trimText(GetControlTextUtf8(m_editId));
    const std::string idCard = trimText(GetControlTextUtf8(m_editIdCard));
    const std::string name = trimText(GetControlTextUtf8(m_editName));
    if (id.empty()) {
        ShowError("工号不能为空");
        SetFocus(m_editId);
        return;
    }
    if (idCard.empty()) {
        ShowError("身份证号不能为空");
        SetFocus(m_editIdCard);
        return;
    }
    if (name.empty()) {
        ShowError("姓名不能为空");
        SetFocus(m_editName);
        return;
    }

    // 登录密码：不做裁剪（空白字符本身不合法）；新增必填，编辑留空表示不改密码
    const std::string password = GetControlTextUtf8(m_editPassword);
    if (m_mode == Mode::New) {
        if (password.empty()) {
            ShowError("新增员工时必须设置登录密码（6-64 位，不含空白字符）");
            SetFocus(m_editPassword);
            return;
        }
        if (!app::isValidAccountPassword(password)) {
            ShowError("登录密码长度需为 6-64 位且不能包含空白字符");
            SetFocus(m_editPassword);
            return;
        }
    } else if (!password.empty() && !app::isValidAccountPassword(password)) {
        // 编辑态先校验密码合法性，避免出现“员工信息已保存但密码不合法”的半成功状态
        ShowError("登录密码长度需为 6-64 位且不能包含空白字符");
        SetFocus(m_editPassword);
        return;
    }

    core::Gender gender = core::Gender::Male;
    const int genderIndex = ComboSelection(m_comboGender);
    if (genderIndex == 1) {
        gender = core::Gender::Female;
    } else if (genderIndex == 2) {
        gender = core::Gender::Other;
    }

    int levelIndex = ComboSelection(m_comboLevelField);
    if (levelIndex < 0 || levelIndex > 9) {
        levelIndex = 0;
    }
    const int positionLevel = levelIndex + 1;

    app::EmployeeService service(db());
    app::ServiceResult result;
    if (m_mode == Mode::Edit) {
        if (m_selectedIndex < 0 || m_selectedIndex >= static_cast<int>(m_items.size())) {
            ShowError("请先在列表中选择要编辑的员工");
            return;
        }
        // 以载入时的原值为基础：保留 active / created_at，仅提交表单可编辑字段
        core::Employee employee = m_editingEmployee;
        employee.id = m_editingEmployee.id;
        employee.id_card = idCard;
        employee.name = name;
        employee.gender = gender;
        employee.position_level = positionLevel;
        result = service.update(roleCode(), employee);
        if (!result.ok) {
            ShowError(result.message.empty() ? "保存员工信息失败" : result.message);
            return;
        }
        if (!password.empty()) {
            const app::ServiceResult resetResult =
                service.resetPassword(roleCode(), employee.id, password);
            if (!resetResult.ok) {
                ShowError("员工信息已保存，但登录密码重置失败：" + resetResult.message);
                ReloadList(true);
                return;
            }
        }
        // 保存成功给出明确反馈，再刷新列表并回到新增态（保留当前筛选条件，密码框清空）
        ShowInfo(result.message.empty() ? "员工信息已更新" : result.message);
        ReloadList(true);
        return;
    }

    // 新增态：同一事务创建员工档案与员工登录账号（用户名=工号，角色=员工，employee_id=工号）
    core::Employee employee;
    employee.id = id;
    employee.id_card = idCard;
    employee.name = name;
    employee.gender = gender;
    employee.position_level = positionLevel;
    employee.active = true;
    employee.created_at.clear();
    employee.updated_at.clear();
    result = service.createWithAccount(roleCode(), employee, password);
    if (!result.ok) {
        ShowError(result.message.empty() ? "保存员工信息失败" : result.message);
        return;
    }
    ShowInfo(result.message.empty() ? "员工信息及登录账号已创建" : result.message);
    ReloadList(true);
}

void EmployeesPage::OnToggleActive() {
    if (!IsAdminRole()) {
        ShowError("仅管理员可以停用或恢复员工");
        return;
    }
    if (m_mode != Mode::Edit || m_selectedIndex < 0 ||
        m_selectedIndex >= static_cast<int>(m_items.size())) {
        ShowError("请先在列表中选择一名员工");
        return;
    }
    const core::Employee target = m_items[static_cast<std::size_t>(m_selectedIndex)];
    app::EmployeeService service(db());
    app::ServiceResult result;

    if (target.active) {
        const std::string message =
            "确定停用员工 " + target.id + "（" + target.name + "）吗？\n"
            "有考勤/薪酬/投诉历史时将保留历史并置为离职；\n无历史记录时将直接删除该员工。";
        if (!Confirm(message)) {
            return;
        }
        result = service.deactivate(roleCode(), target.id);
    } else {
        const std::string message = "确定将员工 " + target.id + "（" + target.name + "）恢复为在职吗？";
        if (!Confirm(message)) {
            return;
        }
        result = service.setActive(roleCode(), target.id, true);
    }

    if (!result.ok) {
        ShowError(result.message.empty() ? "操作失败" : result.message);
        return;
    }
    ShowInfo(result.message.empty() ? "操作成功" : result.message);
    ReloadList(true);
}

} // namespace payroll::ui
