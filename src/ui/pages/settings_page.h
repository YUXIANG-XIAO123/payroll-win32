// PayrollWin32 · 薪酬设置页面（薪酬等级表 / 出勤奖励等级表维护）
#pragma once

#include <string>
#include <vector>

#include "core/model.h"
#include "page_base.h"

namespace payroll::ui {

class SettingsPage final : public PageBase {
public:
    SettingsPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;
    bool OnNotify(NMHDR* header) override;

private:
    void ApplyRoleState();
    void ReloadLevels();
    void LoadSalaryEditorFromLevel(int level);
    void LoadBonusEditorFromLevel(int level);
    void SaveSalaryLevel();
    void SaveBonusLevel();

    // 布局辅助：一段区域（左侧表 + 右侧编辑区）
    int SectionListWidth(int sectionWidth) const;
    void PlaceSection(HWND list, HWND hint, HWND levelLabel, HWND levelCombo,
                      HWND amountLabel, HWND amountEdit, HWND saveButton,
                      int x, int y, int w, int h);

    std::vector<core::SalaryLevel> m_salaryLevels;
    std::vector<core::BonusLevel> m_bonusLevels;

    HWND m_title = nullptr;
    HWND m_desc = nullptr;

    HWND m_salaryList = nullptr;
    HWND m_salaryHint = nullptr;
    HWND m_salaryLevelLabel = nullptr;
    HWND m_salaryLevelCombo = nullptr;
    HWND m_salaryAmountLabel = nullptr;
    HWND m_salaryAmountEdit = nullptr;
    HWND m_salarySave = nullptr;

    HWND m_bonusList = nullptr;
    HWND m_bonusHint = nullptr;
    HWND m_bonusLevelLabel = nullptr;
    HWND m_bonusLevelCombo = nullptr;
    HWND m_bonusAmountLabel = nullptr;
    HWND m_bonusAmountEdit = nullptr;
    HWND m_bonusSave = nullptr;
};

} // namespace payroll::ui
