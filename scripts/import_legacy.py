#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""旧版文本数据导入器（PayrollWin32 · FR-SYS-04）。

只依赖 Python 标准库，解析旧版控制台程序的三个文本数据文件：

- ``salary.txt``             ``level amount``            -> ``salary_levels``
- ``attendance_bonus.txt``   ``level amount``            -> ``bonus_levels``
- ``attendance_records.txt`` 多行记录块                    -> ``attendance``

输出（写入 ``--out`` 目录，默认 ``out/legacy_import/``）：

- ``legacy_import_report.json``  迁移统计报告（成功 / 跳过 / 错误 + 逐条明细）
- ``legacy_import.sql``          可直接交给 SQLite 执行的导入脚本
- ``legacy_import.json``         导入后的结构化数据（供应用层或测试使用）

设计约束
========

1. 只读旧数据，不修改源文件；重复行、格式错误行写入报告，不抛异常、不崩溃。
2. ``attendance_records.txt`` 是旧式多行块::

       员工工号: T0001
       姓名: 张测试
       出勤日期: 2025-1-2 9:0
       出勤状况: 0
       ----------------------

   状态 ``1``（迟到早退）的块在分隔线之前可带 ``迟到开始时间: ...`` /
   ``早退结束时间: ...`` 两行，均为可选。
3. 旧版写出日期时存在“日期与时间拼接”的写法（``年-月-日时:分``，例如
   ``2025-1-39:0`` 表示 2025-01-03 09:00），解析器做容错拆分：

   - 冒号前的数字整体 <= 31 且不超过 2 位时，按“日”解释（此时不携带小时）；
   - 否则依次尝试“前 2 位为日、其余为小时”“前 1 位为日、其余为小时”，
     要求日为 1..31、小时为 0..23、小时最多 2 位；
   - 分钟必须为 0..59；日期必须真实存在（如 2025-02-30 视为错误）。

   该拆分对 ``日+时`` 存在固有歧义（例如 ``312`` 既可读作 31 日 2 时，也可读作
   3 日 12 时），本脚本统一优先取 2 位日期；样例数据避开了歧义写法。
4. 时间字段换算为新库的 ``HH:MM``（迟到开始时间 -> ``late_start``，早退结束时间
   -> ``early_end``）。只有 ``出勤状况 = 1`` 的记录保留时间；其他状态即使旧数据里
   带了时间行也只记录一条 warning 并忽略（FR-ATT-03）。
5. 同一员工同一日期出现多条记录时保留第一条，后续记录记为 ``skip``。
6. SQL 导入策略：
   - ``salary_levels`` / ``bonus_levels`` 按主键 upsert（迁移即同步旧版费率表）；
   - ``attendance`` 仅在目标库已存在对应员工且该 (员工, 日期) 尚未入库时插入，
     保证脚本可重复执行且不会因外键失败；因此执行前需先导入员工档案。

退出码：0 = 解析完成并已写出结果（存在数据级错误也返回 0，错误见报告）；
2 = 源目录或必需文件不可读、或输出目录不可写。
"""

from __future__ import annotations

import argparse
import datetime as _dt
import json
import math
import re
import sys
from pathlib import Path
from typing import Any, Optional

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SRC = REPO_ROOT / "sample" / "legacy"
DEFAULT_OUT = REPO_ROOT / "out" / "legacy_import"

TOOL_NAME = "import_legacy.py"
FORMAT_VERSION = 1

SALARY_FILE = "salary.txt"
BONUS_FILE = "attendance_bonus.txt"
ATTENDANCE_FILE = "attendance_records.txt"

SALARY_LEVEL_MIN, SALARY_LEVEL_MAX = 1, 10
BONUS_LEVEL_MIN, BONUS_LEVEL_MAX = 1, 3
STATUS_MIN, STATUS_MAX = 0, 5
STATUS_LATE_EARLY = 1

YEAR_MIN, YEAR_MAX = 1900, 2100

_ATTENDANCE_FIELDS: tuple[tuple[str, str, re.Pattern[str]], ...] = (
    ("employee_id", "员工工号", re.compile(r"^员工工号\s*[:：]\s*(.*?)\s*$")),
    ("name", "姓名", re.compile(r"^姓名\s*[:：]\s*(.*?)\s*$")),
    ("date_raw", "出勤日期", re.compile(r"^出勤日期\s*[:：]\s*(.*?)\s*$")),
    ("status_raw", "出勤状况", re.compile(r"^出勤状况\s*[:：]\s*(.*?)\s*$")),
    ("late_raw", "迟到开始时间", re.compile(r"^迟到开始时间\s*[:：]\s*(.*?)\s*$")),
    ("early_raw", "早退结束时间", re.compile(r"^早退结束时间\s*[:：]\s*(.*?)\s*$")),
)
_REQUIRED_FIELDS: tuple[tuple[str, str], ...] = (
    ("employee_id", "员工工号"),
    ("name", "姓名"),
    ("date_raw", "出勤日期"),
    ("status_raw", "出勤状况"),
)
_SEPARATOR_RE = re.compile(r"^-{10,}$")


# --------------------------------------------------------------------------- #
# 通用工具
# --------------------------------------------------------------------------- #
def _truncate(text: str, limit: int = 120) -> str:
    text = text.replace("\t", " ").strip()
    return text if len(text) <= limit else text[: limit - 3] + "..."


def _issue(
    file_name: str,
    level: str,
    code: str,
    message: str,
    *,
    line: Optional[int] = None,
    block: Optional[int] = None,
    raw: Optional[str] = None,
) -> dict[str, Any]:
    item: dict[str, Any] = {
        "file": file_name,
        "level": level,  # error = 该行/块被丢弃；skip = 重复被跳过；warning = 已加载但需关注
        "code": code,
        "message": message,
    }
    if block is not None:
        item["block"] = block
    if line is not None:
        item["line"] = line
    if raw is not None:
        item["raw"] = _truncate(raw)
    return item


def _read_text(path: Path, encoding: str) -> tuple[str, str]:
    """读取文本，返回 (文本, 实际编码)。``encoding='auto'`` 时依次尝试 UTF-8、GB18030。"""
    raw = path.read_bytes()
    if raw.startswith(b"\xef\xbb\xbf"):
        raw = raw[3:]
        encoding = "utf-8"
    candidates = ["utf-8", "gb18030"] if encoding == "auto" else [encoding]
    last_error: Optional[UnicodeDecodeError] = None
    for enc in candidates:
        try:
            return raw.decode(enc), enc
        except UnicodeDecodeError as exc:  # 尝试下一种编码
            last_error = exc
    # 理论上 gb18030 极少失败；兜底替换非法字节，保证不崩溃
    return raw.decode("utf-8", errors="replace"), "utf-8(replace)"


def _empty_file_stats(exists: bool, encoding: Optional[str]) -> dict[str, Any]:
    return {
        "exists": exists,
        "encoding": encoding,
        "total_lines": 0,
        "blank_lines": 0,
        "success": 0,
        "skipped": 0,
        "errors": 0,
        "warnings": 0,
    }


def _int_from_text(text: str) -> Optional[int]:
    text = text.strip()
    if not re.fullmatch(r"[+-]?\d+", text):
        return None
    try:
        return int(text)
    except ValueError:
        return None


def _float_from_text(text: str) -> Optional[float]:
    text = text.strip()
    if not text:
        return None
    try:
        value = float(text)
    except ValueError:
        return None
    if not math.isfinite(value):
        return None
    return value


# --------------------------------------------------------------------------- #
# 旧版日期 / 时间解析
# --------------------------------------------------------------------------- #
def _split_day_hour(digits: str) -> tuple[Optional[int], Optional[int]]:
    """把冒号前的数字串拆成 (日, 小时或 None)。规则见模块文档第 3 条。"""
    if not digits.isdigit():
        return None, None
    value = int(digits)
    if len(digits) <= 2 and 1 <= value <= 31:
        return value, None
    if 2 <= len(digits) <= 4:
        day_part, hour_part = digits[:2], digits[2:]
        if (
            day_part
            and hour_part
            and len(hour_part) <= 2
            and 1 <= int(day_part) <= 31
            and 0 <= int(hour_part) <= 23
        ):
            return int(day_part), int(hour_part)
        day_part, hour_part = digits[:1], digits[1:]
        if (
            day_part
            and hour_part
            and len(hour_part) <= 2
            and 1 <= int(day_part) <= 31
            and 0 <= int(hour_part) <= 23
        ):
            return int(day_part), int(hour_part)
    return None, None


def _parse_time_token(token: str) -> tuple[Optional[int], Optional[int], Optional[str]]:
    match = re.fullmatch(r"(\d{1,2})(?::(\d{1,2}))?(?::(\d{1,2}))?", token)
    if not match:
        return None, None, f"无法识别的时间格式: {token!r}"
    hour = int(match.group(1))
    minute = int(match.group(2) or 0)
    if not 0 <= hour <= 23:
        return None, None, f"小时超出范围 0..23: {token!r}"
    if not 0 <= minute <= 59:
        return None, None, f"分钟超出范围 0..59: {token!r}"
    return hour, minute, None


def parse_legacy_datetime(raw: str) -> tuple[Optional[dict[str, Any]], Optional[str]]:
    """解析旧版日期时间文本。

    返回 ``(结果, 错误说明)``；成功时结果为
    ``{"year","month","day","hour","minute","date_iso","time_hm"}``，
    其中 ``hour/minute`` 可能为 ``None``（旧格式只写了日期），``time_hm`` 此时也为 ``None``。
    """
    text = raw.strip().replace("：", ":")
    match = re.match(r"^(\d{4})\s*[-/.]\s*(\d{1,2})\s*[-/.]\s*(.+)$", text)
    if not match:
        return None, "无法识别日期，应为 年-月-日[ 时:分]，例如 2025-1-2 9:0"
    year = int(match.group(1))
    month = int(match.group(2))
    rest = match.group(3).strip()
    if not rest:
        return None, "缺少“日”"

    parts = rest.split()
    hour: Optional[int]
    minute: Optional[int]
    if len(parts) == 1:
        token = parts[0]
        if ":" in token:
            left, _, right = token.partition(":")
            if not left.isdigit() or not right.isdigit():
                return None, f"无法解析“日:分”片段: {token!r}"
            day, hour = _split_day_hour(left)
            if day is None:
                return None, f"无法从 {token!r} 解析出合法的“日/小时”（旧版日期时间拼接）"
            minute = int(right)
        else:
            day, hour = _split_day_hour(token)
            minute = None
            if day is None:
                return None, f"无法解析“日”: {token!r}"
    elif len(parts) == 2:
        day_text, time_text = parts
        if not day_text.isdigit():
            return None, f"“日”不是数字: {day_text!r}"
        day = int(day_text)
        hour, minute, err = _parse_time_token(time_text)
        if err:
            return None, err
    else:
        return None, f"日期字段包含多余内容: {raw.strip()!r}"

    if not YEAR_MIN <= year <= YEAR_MAX:
        return None, f"年份超出合理范围 {YEAR_MIN}..{YEAR_MAX}: {year}"
    if not 1 <= month <= 12:
        return None, f"月份超出范围 1..12: {month}"
    if day is None or not 1 <= day <= 31:
        return None, f"日期超出范围 1..31: {day}"
    if minute is not None and not 0 <= minute <= 59:
        return None, f"分钟超出范围 0..59: {minute}"
    if hour is not None and not 0 <= hour <= 23:
        return None, f"小时超出范围 0..23: {hour}"
    try:
        date_value = _dt.date(year, month, day)
    except ValueError as exc:
        return None, f"日期不存在: {year}-{month}-{day}（{exc}）"

    time_hm: Optional[str] = None
    if hour is not None and minute is not None:
        time_hm = f"{hour:02d}:{minute:02d}"
    return (
        {
            "year": year,
            "month": month,
            "day": day,
            "hour": hour,
            "minute": minute,
            "date_iso": date_value.isoformat(),
            "time_hm": time_hm,
        },
        None,
    )


# --------------------------------------------------------------------------- #
# 等级表（salary.txt / attendance_bonus.txt）
# --------------------------------------------------------------------------- #
def parse_level_table(
    file_name: str,
    text: str,
    *,
    level_min: int,
    level_max: int,
    issues: list[dict[str, Any]],
) -> tuple[list[dict[str, Any]], dict[str, Any]]:
    """解析 ``level amount`` 形式的等级表，重复级别保留首次出现的金额。"""
    stats = _empty_file_stats(True, None)
    records: list[dict[str, Any]] = []
    seen_levels: dict[int, int] = {}
    for line_no, raw_line in enumerate(text.splitlines(), start=1):
        stats["total_lines"] += 1
        line = raw_line.strip()
        if not line:
            stats["blank_lines"] += 1
            continue
        tokens = line.split()
        if len(tokens) != 2:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "BAD_FORMAT",
                    f"应为“级别 金额”两列，实际得到 {len(tokens)} 列",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        level = _int_from_text(tokens[0])
        if level is None:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "BAD_FORMAT",
                    f"级别不是整数: {tokens[0]!r}",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        if not level_min <= level <= level_max:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "INVALID_LEVEL",
                    f"级别 {level} 超出允许范围 {level_min}..{level_max}",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        amount = _float_from_text(tokens[1])
        if amount is None:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "BAD_FORMAT",
                    f"金额不是合法数字: {tokens[1]!r}",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        if amount < 0:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "INVALID_AMOUNT",
                    f"金额不得为负数: {amount}",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        if level in seen_levels:
            stats["skipped"] += 1
            issues.append(
                _issue(
                    file_name,
                    "skip",
                    "DUPLICATE_LEVEL",
                    f"级别 {level} 重复（首次出现在第 {seen_levels[level]} 行），保留首次出现的金额",
                    line=line_no,
                    raw=raw_line,
                )
            )
            continue
        seen_levels[level] = line_no
        records.append({"level": level, "amount": amount, "source_line": line_no})
        stats["success"] += 1
    return records, stats


# --------------------------------------------------------------------------- #
# 考勤记录块（attendance_records.txt）
# --------------------------------------------------------------------------- #
def parse_attendance_records(
    file_name: str,
    text: str,
    issues: list[dict[str, Any]],
) -> tuple[list[dict[str, Any]], dict[str, Any]]:
    """容错解析旧版多行考勤块。"""
    stats = _empty_file_stats(True, None)
    stats["blocks"] = 0
    records: list[dict[str, Any]] = []
    seen_keys: dict[tuple[str, str], int] = {}
    current: Optional[dict[str, Any]] = None

    def start_block(line_no: int, value: str) -> dict[str, Any]:
        stats["blocks"] += 1
        block = {
            "block": stats["blocks"],
            "start_line": line_no,
            "fields": {"employee_id": (value, line_no)},
        }
        return block

    def finish_block(block: dict[str, Any]) -> None:
        fields: dict[str, tuple[str, int]] = block["fields"]
        block_no: int = block["block"]
        start_line: int = block["start_line"]

        missing = [cn for key, cn in _REQUIRED_FIELDS if not fields.get(key, ("", 0))[0].strip()]
        if missing:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "MISSING_FIELD",
                    "记录块缺少必填字段: " + "、".join(missing),
                    line=start_line,
                    block=block_no,
                )
            )
            return

        employee_id = fields["employee_id"][0].strip()
        name = fields["name"][0].strip()
        date_raw, date_line = fields["date_raw"]
        status_raw, status_line = fields["status_raw"]

        parsed_date, date_err = parse_legacy_datetime(date_raw)
        if parsed_date is None:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "INVALID_DATE",
                    f"出勤日期无法解析: {date_err}",
                    line=date_line,
                    block=block_no,
                    raw=date_raw,
                )
            )
            return
        work_date: str = parsed_date["date_iso"]

        status = _int_from_text(status_raw)
        if status is None or not STATUS_MIN <= status <= STATUS_MAX:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "INVALID_STATUS",
                    f"出勤状况必须是 {STATUS_MIN}..{STATUS_MAX} 的整数，实际为 {status_raw!r}",
                    line=status_line,
                    block=block_no,
                    raw=status_raw,
                )
            )
            return

        late_start: Optional[str] = None
        early_end: Optional[str] = None
        raw_late = fields.get("late_raw", ("", 0))[0].strip()
        raw_early = fields.get("early_raw", ("", 0))[0].strip()

        if status != STATUS_LATE_EARLY:
            if raw_late or raw_early:
                stats["warnings"] += 1
                issues.append(
                    _issue(
                        file_name,
                        "warning",
                        "TIMES_IGNORED",
                        f"出勤状况为 {status}（非迟到早退），迟到/早退时间行已忽略",
                        line=fields.get("late_raw", fields.get("early_raw"))[1],
                        block=block_no,
                    )
                )
        else:
            for key, label, target in (
                ("late_raw", "迟到开始时间", "late"),
                ("early_raw", "早退结束时间", "early"),
            ):
                raw_value, field_line = fields.get(key, ("", 0))
                raw_value = raw_value.strip()
                if not raw_value:
                    continue
                parsed_time, time_err = parse_legacy_datetime(raw_value)
                if parsed_time is None:
                    stats["errors"] += 1
                    issues.append(
                        _issue(
                            file_name,
                            "error",
                            "INVALID_TIME",
                            f"{label}无法解析: {time_err}",
                            line=field_line,
                            block=block_no,
                            raw=raw_value,
                        )
                    )
                    return
                if parsed_time["time_hm"] is None:
                    stats["errors"] += 1
                    issues.append(
                        _issue(
                            file_name,
                            "error",
                            "INVALID_TIME",
                            f"{label}缺少可确定的小时/分钟: {raw_value!r}",
                            line=field_line,
                            block=block_no,
                            raw=raw_value,
                        )
                    )
                    return
                if parsed_time["date_iso"] != work_date:
                    stats["warnings"] += 1
                    issues.append(
                        _issue(
                            file_name,
                            "warning",
                            "TIME_DATE_MISMATCH",
                            f"{label}的日期 {parsed_time['date_iso']} 与出勤日期 {work_date} 不一致，仅取时间 {parsed_time['time_hm']}",
                            line=field_line,
                            block=block_no,
                            raw=raw_value,
                        )
                    )
                if target == "late":
                    late_start = parsed_time["time_hm"]
                else:
                    early_end = parsed_time["time_hm"]

        key = (employee_id, work_date)
        if key in seen_keys:
            stats["skipped"] += 1
            issues.append(
                _issue(
                    file_name,
                    "skip",
                    "DUPLICATE_RECORD",
                    f"员工 {employee_id} 在 {work_date} 已有记录（首次出现在第 {seen_keys[key]} 块），保留首次出现的记录",
                    line=start_line,
                    block=block_no,
                )
            )
            return

        seen_keys[key] = block_no
        records.append(
            {
                "employee_id": employee_id,
                "name": name,
                "work_date": work_date,
                "status": status,
                "late_start": late_start,
                "early_end": early_end,
                "source_block": block_no,
                "source_line": start_line,
            }
        )
        stats["success"] += 1

    for line_no, raw_line in enumerate(text.splitlines(), start=1):
        stats["total_lines"] += 1
        stripped = raw_line.strip()
        if not stripped:
            stats["blank_lines"] += 1
            continue

        if _SEPARATOR_RE.match(stripped):
            if current is None:
                stats["warnings"] += 1
                issues.append(
                    _issue(
                        file_name,
                        "warning",
                        "ORPHAN_SEPARATOR",
                        "分隔线前没有记录块，已忽略",
                        line=line_no,
                    )
                )
            else:
                finish_block(current)
                current = None
            continue

        matched_field: Optional[tuple[str, str]] = None
        for key, label, pattern in _ATTENDANCE_FIELDS:
            match = pattern.match(stripped)
            if match:
                matched_field = (key, match.group(1))
                break

        if matched_field is not None:
            key, value = matched_field
            if key == "employee_id":
                if current is not None:
                    # 旧块未写分隔线就开始了新块：容错结算旧块并记 warning
                    stats["warnings"] += 1
                    issues.append(
                        _issue(
                            file_name,
                            "warning",
                            "MISSING_SEPARATOR",
                            f"上一记录块（第 {current['start_line']} 行开始）缺少分隔线，已按块结束处理",
                            line=line_no,
                            block=current["block"],
                        )
                    )
                    finish_block(current)
                    current = None
                current = start_block(line_no, value)
                continue
            if current is None:
                stats["errors"] += 1
                issues.append(
                    _issue(
                        file_name,
                        "error",
                        "UNRECOGNIZED_LINE",
                        "记录块之外出现字段行，缺少“员工工号”起始行",
                        line=line_no,
                        raw=raw_line,
                    )
                )
                continue
            if key in current["fields"]:
                stats["warnings"] += 1
                issues.append(
                    _issue(
                        file_name,
                        "warning",
                        "DUPLICATE_FIELD",
                        f"同一记录块内字段“{key}”重复出现，保留首次出现的值",
                        line=line_no,
                        block=current["block"],
                        raw=raw_line,
                    )
                )
                continue
            current["fields"][key] = (value, line_no)
            continue

        # 其他无法识别的行
        if current is None:
            stats["errors"] += 1
            issues.append(
                _issue(
                    file_name,
                    "error",
                    "UNRECOGNIZED_LINE",
                    "无法识别的行（不在任何记录块内）",
                    line=line_no,
                    raw=raw_line,
                )
            )
        else:
            stats["warnings"] += 1
            issues.append(
                _issue(
                    file_name,
                    "warning",
                    "UNKNOWN_LINE_IN_BLOCK",
                    "记录块内出现无法识别的行，已忽略",
                    line=line_no,
                    block=current["block"],
                    raw=raw_line,
                )
            )

    if current is not None:  # 文件末尾没有分隔线的最后一个块，仍尝试解析
        finish_block(current)

    return records, stats


# --------------------------------------------------------------------------- #
# 输出：JSON 数据 + SQL + 报告
# --------------------------------------------------------------------------- #
def _sql_str(value: Optional[str]) -> str:
    if value is None:
        return "NULL"
    return "'" + value.replace("'", "''") + "'"


def _sql_num(value: float) -> str:
    return repr(float(value))


def build_import_sql(
    source_label: str,
    salary_levels: list[dict[str, Any]],
    bonus_levels: list[dict[str, Any]],
    attendance: list[dict[str, Any]],
    summary: dict[str, int],
) -> str:
    lines: list[str] = [
        f"-- PayrollWin32 legacy import SQL (generated by scripts/{TOOL_NAME})",
        f"-- source: {source_label}",
        (
            "-- summary: success={success} skipped={skipped} errors={errors}; "
            "see legacy_import_report.json for details"
        ).format(**summary),
        "--",
        "-- Notes:",
        "--   * salary_levels / bonus_levels are upserted by primary key;",
        "--   * attendance rows are inserted only when the employee exists in the target DB",
        "--     (import employees first) and the (employee_id, work_date) key is absent,",
        "--     so this script is idempotent and safe to re-run.",
        "PRAGMA foreign_keys = ON;",
        "BEGIN IMMEDIATE;",
        "",
        f"-- salary_levels: {len(salary_levels)} row(s)",
    ]
    for row in salary_levels:
        lines.append(
            f"INSERT INTO salary_levels (level, amount) VALUES ({row['level']}, {_sql_num(row['amount'])})"
            " ON CONFLICT(level) DO UPDATE SET amount = excluded.amount;"
        )
    lines.append("")
    lines.append(f"-- bonus_levels: {len(bonus_levels)} row(s)")
    for row in bonus_levels:
        lines.append(
            f"INSERT INTO bonus_levels (level, amount) VALUES ({row['level']}, {_sql_num(row['amount'])})"
            " ON CONFLICT(level) DO UPDATE SET amount = excluded.amount;"
        )
    lines.append("")
    lines.append(f"-- attendance: {len(attendance)} accepted row(s)")
    for row in attendance:
        employee = _sql_str(row["employee_id"])
        work_date = _sql_str(row["work_date"])
        note = _sql_str("legacy:" + row["name"])
        lines.append(
            "INSERT INTO attendance (employee_id, work_date, status, late_start, early_end, note)"
        )
        lines.append(
            "SELECT {emp}, {date}, {status}, {late}, {early}, {note}".format(
                emp=employee,
                date=work_date,
                status=row["status"],
                late=_sql_str(row["late_start"]),
                early=_sql_str(row["early_end"]),
                note=note,
            )
        )
        lines.append(
            f"WHERE EXISTS (SELECT 1 FROM employees WHERE id = {employee})"
        )
        lines.append(
            f"  AND NOT EXISTS (SELECT 1 FROM attendance WHERE employee_id = {employee} AND work_date = {work_date});"
        )
    lines.append("")
    lines.append("COMMIT;")
    lines.append("")
    return "\n".join(lines)


def _write_json(path: Path, payload: Any) -> None:
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")


# --------------------------------------------------------------------------- #
# 主流程
# --------------------------------------------------------------------------- #
def run_import(src_dir: Path, out_dir: Path, encoding: str = "auto") -> tuple[int, dict[str, Any]]:
    src_dir = Path(src_dir)
    out_dir = Path(out_dir)
    source_label = os_display_path(src_dir)

    issues: list[dict[str, Any]] = []
    files_report: dict[str, Any] = {}
    missing_files: list[str] = []

    def load(file_name: str) -> Optional[tuple[str, str]]:
        path = src_dir / file_name
        if not path.is_file():
            missing_files.append(file_name)
            stats = _empty_file_stats(False, None)
            files_report[file_name] = stats
            issues.append(
                _issue(file_name, "error", "FILE_MISSING", f"源文件不存在: {path}")
            )
            return None
        text, used_encoding = _read_text(path, encoding)
        return text, used_encoding

    # ---- 1. 薪酬等级表 -----------------------------------------------------
    salary_levels: list[dict[str, Any]] = []
    loaded = load(SALARY_FILE)
    if loaded is not None:
        text, used_encoding = loaded
        salary_levels, stats = parse_level_table(
            SALARY_FILE,
            text,
            level_min=SALARY_LEVEL_MIN,
            level_max=SALARY_LEVEL_MAX,
            issues=issues,
        )
        stats["encoding"] = used_encoding
        files_report[SALARY_FILE] = stats

    # ---- 2. 出勤奖励等级表 -------------------------------------------------
    bonus_levels: list[dict[str, Any]] = []
    loaded = load(BONUS_FILE)
    if loaded is not None:
        text, used_encoding = loaded
        bonus_levels, stats = parse_level_table(
            BONUS_FILE,
            text,
            level_min=BONUS_LEVEL_MIN,
            level_max=BONUS_LEVEL_MAX,
            issues=issues,
        )
        stats["encoding"] = used_encoding
        files_report[BONUS_FILE] = stats

    # ---- 3. 考勤记录 -------------------------------------------------------
    attendance: list[dict[str, Any]] = []
    loaded = load(ATTENDANCE_FILE)
    if loaded is not None:
        text, used_encoding = loaded
        attendance, stats = parse_attendance_records(ATTENDANCE_FILE, text, issues)
        stats["encoding"] = used_encoding
        files_report[ATTENDANCE_FILE] = stats

    if missing_files:
        # 必需文件缺失属于环境错误，不产出半套 SQL
        report = {
            "tool": TOOL_NAME,
            "format_version": FORMAT_VERSION,
            "status": "failed",
            "message": "缺少必需的旧版数据文件: " + ", ".join(missing_files),
            "source_dir": source_label,
            "files": files_report,
            "issues": issues,
            "summary": {"success": 0, "skipped": 0, "errors": len(issues), "warnings": 0},
        }
        return 2, report

    summary = {
        "success": sum(f["success"] for f in files_report.values()),
        "skipped": sum(f["skipped"] for f in files_report.values()),
        "errors": sum(f["errors"] for f in files_report.values()),
        "warnings": sum(f["warnings"] for f in files_report.values()),
    }

    generated_at = _dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    sql_name = "legacy_import.sql"
    data_name = "legacy_import.json"
    report_name = "legacy_import_report.json"

    report = {
        "tool": TOOL_NAME,
        "format_version": FORMAT_VERSION,
        "status": "ok",
        "generated_at": generated_at,
        "source_dir": source_label,
        "outputs": {"sql": sql_name, "data": data_name, "report": report_name},
        "files": files_report,
        "summary": summary,
        "assumptions": [
            "同一员工同一日期出现多条考勤块时保留第一条，其余记为 skip（DUPLICATE_RECORD）。",
            "等级表同一级别出现多行时保留首次出现的金额，其余记为 skip（DUPLICATE_LEVEL）。",
            "仅出勤状况=1（迟到早退）保留迟到开始时间/早退结束时间，并转换为 HH:MM；其他状态的时间行忽略并记 warning。",
            "旧版“日+时”拼接写法优先按 2 位日期拆分（见脚本模块文档），样例数据不含歧义写法。",
            "导入 SQL 中 attendance 仅在目标库已存在该员工且同键记录不存在时插入；需先导入员工档案。",
        ],
        "issues": issues,
    }

    data_payload = {
        "format_version": FORMAT_VERSION,
        "generated_at": generated_at,
        "source_dir": source_label,
        "salary_levels": salary_levels,
        "bonus_levels": bonus_levels,
        "attendance": attendance,
        "summary": summary,
    }

    sql_text = build_import_sql(source_label, salary_levels, bonus_levels, attendance, summary)

    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        _write_json(out_dir / report_name, report)
        _write_json(out_dir / data_name, data_payload)
        (out_dir / sql_name).write_text(sql_text, encoding="utf-8", newline="\n")
    except OSError as exc:
        report["status"] = "failed"
        report["message"] = f"写出结果失败: {exc}"
        return 2, report

    return 0, report


def os_display_path(path: Path) -> str:
    """尽量以正斜杠展示路径，便于跨平台阅读与写入报告。"""
    try:
        resolved = path.resolve()
    except OSError:
        resolved = path
    try:
        relative = resolved.relative_to(REPO_ROOT)
        return relative.as_posix()
    except ValueError:
        return resolved.as_posix()


def _print_console_summary(report: dict[str, Any], out_dir: Path) -> None:
    print(f"[{TOOL_NAME}] status={report.get('status')} source={report.get('source_dir')}")
    if report.get("status") != "ok":
        print(f"[{TOOL_NAME}] {report.get('message', '')}")
        for item in report.get("issues", []):
            print(f"  - {item.get('file')}: {item.get('code')} {item.get('message')}")
        return
    for name, stats in report["files"].items():
        print(
            "  {:<24} success={:<3} skipped={:<2} errors={:<2} warnings={:<2} encoding={}".format(
                name,
                stats["success"],
                stats["skipped"],
                stats["errors"],
                stats["warnings"],
                stats.get("encoding"),
            )
        )
    summary = report["summary"]
    print(
        "  {:<24} success={:<3} skipped={:<2} errors={:<2} warnings={:<2}".format(
            "TOTAL",
            summary["success"],
            summary["skipped"],
            summary["errors"],
            summary["warnings"],
        )
    )
    print(f"  report: {(out_dir / 'legacy_import_report.json').as_posix()}")
    print(f"  sql   : {(out_dir / 'legacy_import.sql').as_posix()}")
    print(f"  data  : {(out_dir / 'legacy_import.json').as_posix()}")


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="解析旧版 PayrollWin32 文本数据并生成迁移报告、导入 SQL 与 JSON 数据。",
    )
    parser.add_argument("--src", default=str(DEFAULT_SRC), help="旧版数据目录（默认 sample/legacy）")
    parser.add_argument("--out", default=str(DEFAULT_OUT), help="输出目录（默认 out/legacy_import）")
    parser.add_argument(
        "--encoding",
        default="auto",
        choices=["auto", "utf-8", "gb18030"],
        help="源文件编码（默认 auto：先 UTF-8 后 GB18030）",
    )
    args = parser.parse_args(argv)

    exit_code, report = run_import(Path(args.src), Path(args.out), args.encoding)
    _print_console_summary(report, Path(args.out))
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
