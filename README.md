# 员工薪酬与考勤管理系统（Win32）

大一实训时写过的两个小项目：一个是控制台版的考勤/薪酬程序，一个是 Win32 界面的薪资可视化小工具。当时功能都很简陋，一直觉得有点遗憾，所以现在重新做一版：界面还是用纯 Win32 API 手写，业务按控制台版那套补全，数据改存 SQLite。

## 功能

- 员工档案：增删改查、工号/身份证唯一校验、职位级别 1–10、在职状态、搜索
- 考勤管理：正常 / 迟到早退 / 请假 / 周末加班 / 节假日放假 / 节假日加班，按月统计
- 薪酬设置：职位薪酬等级表、出勤奖励等级表
- 月度结算：基本工资、迟到早退扣款、加班费、12 月年度奖励
- 投诉：员工提交，管理员查看和处理
- 报表：月度汇总、员工薪资柱状图、CSV 导出
- 其他：SQLite（用 Windows 自带的 winsqlite3）单文件数据库、结算前自动备份、操作日志

## 环境

- Windows 10/11 x64
- Visual Studio 2022（v143 工具集，安装「使用 C++ 的桌面开发」）
- Windows SDK 10.0

## 编译运行

1. 用 Visual Studio 2022 打开 `PayrollWin32.sln`
2. 选择 `Debug | x64`
3. 生成解决方案（Ctrl+Shift+B），然后按 Ctrl+F5 运行 `PayrollWin32`

测试工程有两个：

- `PayrollCoreTests`：核心薪酬规则单测（289 项检查）
- `PayrollM2Tests`：数据层 + 服务层集成测试（M2）

生成后可直接运行 `build\x64\Debug\PayrollCoreTests.exe` 和 `build\x64\Debug\PayrollM2Tests.exe`。

当前界面还是 M1 的骨架：左边导航可以切页，右边是占位说明，业务页面后面接着做。编译输出在 `build\x64\Debug\` 下。

## 目录

```text
src/core/     业务模型和薪酬规则（纯 C++，不依赖 Win32/SQLite）
src/data/     SQLite 存取（待实现）
src/app/      服务层（待实现）
src/ui/       Win32 界面
src/util/     工具函数
tests/        单元测试
db/           建表脚本
res/          资源文件（清单、rc）
docs/         需求、数据库、架构、进度、测试计划
sample/       测试数据
scripts/      辅助脚本
third_party/  第三方源码
```

## 文档

- [需求规格](docs/01-requirements.md)
- [数据库设计](docs/02-database.md)
- [架构设计](docs/03-architecture.md)
- [进度与验收](docs/04-roadmap.md)
- [测试计划](docs/05-test-plan.md)

## 进度

- [x] 需求、表结构、架构文档
- [x] 核心薪酬规则 + 单元测试（289 条检查全部通过）
- [x] 主窗口骨架编译通过并运行（导航、角色下拉、状态栏、DPI 清单）
- [x] SQLite 数据层 + 服务层代码
- [x] M2 数据层 / 服务层测试通过（数据层全部通过，服务层 386 项检查 0 失败）
- [x] M3 业务页面代码（员工/考勤/薪酬设置/结算/投诉，待实机验证）
- [ ] M3 页面实机验收
- [ ] 图表、CSV 导出、备份
- [ ] 验收与发布

细节见 [docs/04-roadmap.md](docs/04-roadmap.md)。
