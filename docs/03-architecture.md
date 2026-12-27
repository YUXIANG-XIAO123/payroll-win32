# 03 · 架构设计

## 1. 总体分层

```text
┌──────────────────────────────────────────────┐
│  UI 层（src/ui）                             │
│  Win32 窗口 / 菜单 / ListView / 对话框 / GDI │
│  只做：展示、收集输入、调用 App 服务、捕获错误 │
└──────────────────────┬───────────────────────┘
                       │ 调用（纯 C++ 接口）
┌──────────────────────▼───────────────────────┐
│  App 服务层（src/app）                       │
│  EmployeeService / AttendanceService          │
│  PayrollService / ComplaintService / Report  │
│  事务边界、权限（角色）检查、审计日志          │
└──────────────────────┬───────────────────────┘
                       │
┌──────────────────────▼───────────────────────┐
│  Core 领域层（src/core）                     │
│  实体、枚举、薪酬/奖励规则（纯函数，可单测）   │
└──────────────────────┬───────────────────────┘
                       │ 依赖接口（Repository）
┌──────────────────────▼───────────────────────┐
│  Data 层（src/data）                         │
│  SqliteDatabase / Repository 实现 / 迁移/备份  │
└──────────────────────────────────────────────┘
```

### 依赖方向

- `ui → app → core`、`app → data`、`data → core`（仅数据结构）
- `core` **不依赖** Win32 与 SQLite；`data` **不依赖** Win32 窗口
- 禁止 UI 直接拼接 SQL、禁止 UI 内写金额计算公式

## 2. 线程与消息模型

- 主线程负责全部 UI 与消息循环；v1 不做后台线程，`WM_PAINT`/按钮命令内同步调用服务层；
- 数据量按 NFR-01 控制（1000 员工 / 10 万考勤），SQLite 带索引查询毫秒级；
- 如后续出现耗时操作（大批量导入、报表导出），通过工作线程 + `PostMessage(WM_APP_xxx)` 回主线程，不直接在子线程碰控件。

## 3. Win32 界面约定

| 项 | 约定 |
| --- | --- |
| 入口 | `wWinMain`，注册窗口类 `PayrollMainWindow` |
| 字符集 | 全项目 Unicode（`UNICODE`/`_UNICODE`），只用 `W` 后缀 API |
| 视觉样式 | 资源清单启用 Common Controls v6，按钮/ListView 使用系统主题 |
| DPI | 清单声明 PerMonitorV2；字体使用 `SystemParametersInfo(SPI_GETNONCLIENTMETRICS)` 获取系统 UI 字体并按 DPI 缩放 |
| 布局 | 主窗口左侧导航 + 右侧页面容器 + 底部状态栏；控件创建/`WM_SIZE` 时按客户区重排 |
| 列表 | 统一使用 `WC_LISTVIEW`（`LVS_REPORT` + `LVS_OWNERDATA` 或常规模式），整行选中、双缓冲 |
| 页面切换 | 每页对应独立子窗口（`CreateWindowEx` 子类化）或 Tab 页；v1 采用左侧 ListView/按钮导航 + 右侧子窗口显示/隐藏，避免 `TabCtrl` 内嵌复杂布局 |
| 图表 | 子窗口自绘：`WM_PAINT` 中先绘制到内存 DC，再 `BitBlt` 到屏幕，避免闪烁 |
| 输入对话框 | 模态对话框（`DialogBoxParamW`）资源 + 校验；不使用 `MessageBox` 做复杂表单 |
| 错误提示 | 服务层返回 `Result<T>`（错误码 + 中文说明），UI 统一用 `MessageBoxW`/状态栏展示 |

## 4. 目录与模块

```text
src/
├─ core/
│  ├─ model.h          Employee / AttendanceRecord / PayrollItem / Complaint ...
│  ├─ salary_rules.h   calculateDeduction / calculateOvertime / bonusLevel ...
│  └─ money.h          金额四舍五入与格式化
├─ data/
│  ├─ database.h/.cpp  SQLite 打开、语句封装、事务 RAII、备份
│  ├─ migrations.*     建表与版本迁移
│  └─ repositories.*   各实体 CRUD
├─ app/
│  ├─ employee_service.*
│  ├─ attendance_service.*
│  ├─ payroll_service.*
│  ├─ complaint_service.*
│  └─ report_service.*
├─ ui/
│  ├─ main_window.*    主框架、导航、状态栏、角色切换
│  ├─ pages/           employees_page / attendance_page / payroll_page ...
│  ├─ dialogs/         employee_dialog / attendance_dialog / complaint_dialog ...
│  ├─ chart_view.*     GDI 柱状图控件
│  └─ win32_util.*     字体、DPI、ListView 辅助
└─ util/
   ├─ encoding.*       UTF-8 ↔ UTF-16
   ├─ csv_writer.*     UTF-8 BOM CSV
   └─ time_util.*      YYYY-MM-DD / YYYY-MM 校验
```

## 5. 错误处理

- 领域错误用 `ErrorCode` 枚举（如 `DuplicateEmployeeId`、`InvalidDate`、`NoPayrollData`），服务层带中文消息返回，不抛异常跨层；
- SQLite 失败记录 `sqlite3_errmsg` 并转换为 `DataError`；事务 RAII 保证回滚；
- 不允许吞错：所有失败在状态栏/对话框提示并写 `audit_log`（必要时）。

## 6. 编码与构建

- 所有 `.h/.cpp` 保存为 **UTF-8**，MSVC 编译选项 `/utf-8`；源代码中文字符串统一用 `L"..."` 宽字面量；
- 编译选项：`/std:c++17 /W4 /permissive- /utf-8`，禁用 `strcpy/sprintf/scanf` 等不安全函数的使用；
- 目标平台：`x64`；Windows 10 1809+（目标 Windows 11 25H2）；
- 数据层通过 Windows SDK 自带的 `winsqlite3`（SDK 头文件标注 3.43.2，系统 DLL 实测 3.53.4）访问数据库，头文件 `<winsqlite/winsqlite3.h>`，链接 `winsqlite3.lib`；不引入额外源码或 DLL，数据库访问集中在 `src/data/database.cpp`，后续如需脱离系统 DLL 可替换为 amalgamation 而接口不变；
- 应用服务集中声明在 `src/app/services.h`、实现在 `src/app/services.cpp`（M2 阶段保持单文件，规模变大后再按服务拆分）。

## 7. 关键数据流示例：月度结算

```text
UI 选择月份 → PayrollService::generate(period)
  ├─ 校验 period 格式 + 仅允许已过月份/当月
  ├─ 备份数据库（Online Backup）
  ├─ 开启事务
  ├─ 读取在职员工 + 薪酬等级表
  ├─ 读取该月考勤记录 → 统计扣款次数 / 周末加班 / 节假日加班
  ├─ 调用 core::calculateMonthlyPay(employee, stats, levels)
  ├─ 12 月：统计全年迟到早退记录数 → 奖励等级 → bonus
  ├─ 写入 payroll（UPSERT）
  ├─ 写 audit_log('payroll.generate')
  └─ COMMIT
UI 刷新薪酬页 / 报表页
```

## 8. 测试策略

| 层级 | 方式 |
| --- | --- |
| Core | 纯函数单元测试：工资、扣款、加班、奖励等级、金额舍入边界 |
| Data | 临时文件 SQLite 集成测试：建表、唯一约束、事务回滚、备份 |
| App | 服务层用例测试：新增员工→录考勤→结算→查询报表全链路 |
| UI | 手动验收清单（docs/04-roadmap.md）+ 截图记录 |
| 回归 | 固定样例集 + 旧版结果对照（docs/01-requirements.md 第 4.5 节） |
