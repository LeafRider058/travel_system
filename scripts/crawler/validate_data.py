#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""数据自检：对 data/raw/attractions.csv 做条数、字段完整性、去重、编码与坐标校验。

用法：
    python scripts/crawler/validate_data.py          # 校验，全部通过返回 0

校验项（任一不通过即返回 1，便于 CI/答辩时一键验证）：
  1. 文件存在且为 UTF-8 无 BOM 编码；
  2. 行数满足课程底线（景区/校园 >= 200）；
  3. 关键字段非空率（name / longitude / latitude / category 必须 100%）；
  4. qid 与坐标无重复、无非法值；
  5. 经纬度落在合理范围，且在中国大陆 + 港澳台的大致外接框内；
  6. 数值字段可按数值解析（pageviews_2025 / popularity_score / sitelinks）；
  7. 文本字段无换行残留、无 HTML 标签、无 wikitext 残留标记。
"""

import csv
import math
import os
import re
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CSV_PATH = os.path.join(REPO_ROOT, "data", "raw", "attractions.csv")

MIN_ROWS = 200
REQUIRED_FIELDS = ["name", "longitude", "latitude", "category", "qid"]
NUMERIC_FIELDS = ["pageviews_2025", "popularity_score", "sitelinks"]
# 中国大陆 + 香港 + 澳门 + 台湾的外接框（含南海诸岛，略宽松）
CHINA_BBOX = (73.0, 3.0, 136.5, 53.6)

WIKITEXT_MARKS = ("[[", "]]", "{{", "}}", "'''", "<ref", "|-", "|}", "&nbsp;")
HTML_MARKS = ("<br", "<span", "<div", "<p>", "&amp;", "&lt;", "&gt;")


def fail(msgs, msg):
    msgs.append(msg)


def main():
    problems = []
    notes = []

    if not os.path.exists(CSV_PATH):
        print("[FAIL] 缺少 %s" % CSV_PATH)
        return 1

    raw = open(CSV_PATH, "rb").read()
    if raw.startswith(b"\xef\xbb\xbf"):
        fail(problems, "文件带 UTF-8 BOM，CSV 消费方可能解析出脏列")
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        print("[FAIL] 非 UTF-8 编码：%s" % exc)
        return 1
    if "\r" in text:
        fail(problems, "存在 CRLF 换行，仓库规范要求 LF")

    rows = list(csv.DictReader(text.splitlines()))
    print("文件      : %s" % os.path.relpath(CSV_PATH, REPO_ROOT))
    print("数据行数  : %d" % len(rows))

    if len(rows) < MIN_ROWS:
        fail(problems, "行数 %d 低于课程底线 %d" % (len(rows), MIN_ROWS))

    if not rows:
        print("[FAIL] 无数据行")
        return 1

    fields = list(rows[0].keys())
    print("字段(%2d) : %s" % (len(fields), ", ".join(fields)))

    for f in REQUIRED_FIELDS:
        if f not in fields:
            fail(problems, "缺少必需字段 %s" % f)

    # 关键字段非空率
    print("\n关键字段非空率：")
    for f in fields:
        filled = sum(1 for r in rows if (r.get(f) or "").strip())
        pct = 100.0 * filled / len(rows)
        flag = ""
        if f in REQUIRED_FIELDS and filled != len(rows):
            fail(problems, "必需字段 %s 存在空值（%d/%d）" % (f, filled, len(rows)))
            flag = "  <-- 必需"
        print("  %-16s %5d/%-5d %6.1f%%%s" % (f, filled, len(rows), pct, flag))

    # 去重
    qids = [r["qid"].strip() for r in rows if r.get("qid")]
    dup_qid = len(qids) - len(set(qids))
    if dup_qid:
        fail(problems, "qid 重复 %d 条" % dup_qid)

    coord_keys = [
        ("%.4f" % float(r["longitude"]), "%.4f" % float(r["latitude"]))
        for r in rows
        if (r.get("longitude") or "").strip() and (r.get("latitude") or "").strip()
    ]
    dup_coord = len(coord_keys) - len(set(coord_keys))
    if dup_coord:
        notes.append("坐标（4 位小数）相同的有 %d 条，可能是同名景点或数据源坐标粗粒度，需人工抽查" % dup_coord)

    name_dup = {}
    for r in rows:
        name_dup[r["name"]] = name_dup.get(r["name"], 0) + 1
    repeated = {k: v for k, v in name_dup.items() if v > 1}
    if repeated:
        notes.append("重名景点 %d 个，例如：%s" % (
            len(repeated), "、".join(list(repeated)[:5])))

    # 坐标范围
    out_of_bbox, bad_coord = [], []
    for r in rows:
        try:
            lon = float(r["longitude"])
            lat = float(r["latitude"])
        except (TypeError, ValueError):
            bad_coord.append(r.get("qid") or r.get("name"))
            continue
        if math.isnan(lon) or math.isnan(lat) or not (abs(lon) <= 180 and abs(lat) <= 90):
            bad_coord.append(r.get("qid") or r.get("name"))
            continue
        lon_min, lat_min, lon_max, lat_max = CHINA_BBOX
        if not (lon_min <= lon <= lon_max and lat_min <= lat <= lat_max):
            out_of_bbox.append("%s(%s,%s)" % (r["name"], r["longitude"], r["latitude"]))
    if bad_coord:
        fail(problems, "坐标非法 %d 条：%s" % (len(bad_coord), ", ".join(bad_coord[:8])))
    if out_of_bbox:
        fail(problems, "坐标超出中国范围 %d 条：%s" % (len(out_of_bbox), ", ".join(out_of_bbox[:8])))

    # 数值字段
    print("\n数值字段解析：")
    for f in NUMERIC_FIELDS:
        if f not in fields:
            continue
        bad = 0
        for r in rows:
            v = (r.get(f) or "").strip()
            if not v:
                continue
            try:
                float(v)
            except ValueError:
                bad += 1
        print("  %-16s 非法值 %d 条" % (f, bad))
        if bad:
            fail(problems, "数值字段 %s 有 %d 条非法值" % (f, bad))

    # 文本卫生
    dirty = []
    for r in rows:
        for f, v in r.items():
            if not v:
                continue
            if "\n" in v or "\r" in v:
                dirty.append("%s.%s(换行)" % (r["qid"], f))
            if any(m in v for m in WIKITEXT_MARKS):
                dirty.append("%s.%s(wikitext)" % (r["qid"], f))
            if any(m in v for m in HTML_MARKS):
                dirty.append("%s.%s(html)" % (r["qid"], f))
    if dirty:
        fail(problems, "文本字段不干净 %d 处：%s" % (len(dirty), "; ".join(dirty[:6])))

    # 结果
    print("\n" + "=" * 58)
    if notes:
        print("提示：")
        for n in notes:
            print("  - %s" % n)
    if problems:
        print("校验失败（%d 项）：" % len(problems))
        for p in problems:
            print("  [FAIL] %s" % p)
        return 1
    print("校验通过：%d 行，%d 列，无重复/无非法坐标/无脏文本" % (len(rows), len(fields)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
