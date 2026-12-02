#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""景点基础数据爬取：Wikidata（清单/坐标/类别）+ 维基百科（热度/简介/开放信息）。

数据来源全部为开放数据，无需鉴权：
  1. Wikidata SPARQL  —— 位于中国的旅游景区/景点清单，含经纬度、类别、所属行政区、官网。
  2. Wikimedia Pageviews API —— 中文维基对应条目的年度浏览量，作为「热度」客观指标。
  3. Wikimedia Core REST API —— 中文维基条目 wikitext，抽取首段简介、开放时间、门票。

用法：
    python scripts/crawler/fetch_attractions.py fetch     # 联网抓取，写入 data/raw/*.json
    python scripts/crawler/fetch_attractions.py build     # 仅由已抓取的 json 生成 csv（离线、可复现）
    python scripts/crawler/fetch_attractions.py all       # fetch + build

设计要点：
  * 三阶段产物分别落盘（sparql.json / enrich.json / attractions.csv），fetch 与 build 解耦，
    因此「只要仓库里有 json，就能离线复现 csv」，便于课程答辩时重复验证。
  * enrich 阶段支持断点续跑：每处理 N 条即回写一次，中断后重跑会跳过已完成条目。
  * 全程串行 + 固定间隔 + 429 退避，避免触发维基媒体限流。
"""

import argparse
import csv
import json
import os
import re
import sys
import time
from datetime import datetime, timezone

import requests

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RAW_DIR = os.path.join(REPO_ROOT, "data", "raw")

SPARQL_PATH = os.path.join(RAW_DIR, "attractions_sparql.json")
ENRICH_PATH = os.path.join(RAW_DIR, "attractions_enrich.json")
CSV_PATH = os.path.join(RAW_DIR, "attractions.csv")
META_PATH = os.path.join(RAW_DIR, "attractions.meta.json")

USER_AGENT = (
    "travel-system-course-project/0.1 "
    "(https://gitee.com/chen-yexiang/travel_system; BUPT data-structure coursework)"
)

SPARQL_ENDPOINT = "https://query.wikidata.org/sparql"
PAGEVIEWS_ENDPOINT = (
    "https://wikimedia.org/api/rest_v1/metrics/pageviews/per-article/"
    "zh.wikipedia/all-access/user/{title}/monthly/20250101/20251201"
)
WIKITEXT_ENDPOINT = "https://api.wikimedia.org/core/v1/wikipedia/zh/page/{title}"

REQUEST_DELAY = 0.8       # 秒，串行请求间隔
MAX_RETRIES = 5
TIMEOUT = 45

# 中国大致经纬度范围，用于校验坐标是否落在境内（不含境外飞地）
CHINA_BBOX = (73.0, 3.0, 136.0, 54.0)  # lon_min, lat_min, lon_max, lat_max

SPARQL_QUERY = """
SELECT ?item ?itemLabel ?itemDescription ?coord ?sl ?zhTitle
  (GROUP_CONCAT(DISTINCT ?typeLbl; separator="|") AS ?types)
  (GROUP_CONCAT(DISTINCT ?typeLblEn; separator="|") AS ?typesEn)
  (GROUP_CONCAT(DISTINCT ?adminLbl; separator="|") AS ?admins)
  (GROUP_CONCAT(DISTINCT ?ancLbl; separator="|") AS ?ancestors)
  (GROUP_CONCAT(DISTINCT ?provLbl; separator="|") AS ?provinces)
  (GROUP_CONCAT(DISTINCT ?site; separator="|") AS ?websites)
WHERE {
  ?item wdt:P31/wdt:P279* wd:Q570116 ; wdt:P625 ?coord .
  { ?item wdt:P17 wd:Q148 } UNION { ?item wdt:P131/wdt:P17 wd:Q148 }
  OPTIONAL { ?item schema:description ?itemDescription FILTER(LANG(?itemDescription)="zh") }
  OPTIONAL { ?item wdt:P31 ?type .
             OPTIONAL { ?type rdfs:label ?typeLbl FILTER(LANG(?typeLbl)="zh") }
             OPTIONAL { ?type rdfs:label ?typeLblEn FILTER(LANG(?typeLblEn)="en") } }
  OPTIONAL { ?item wdt:P131 ?admin . ?admin rdfs:label ?adminLbl FILTER(LANG(?adminLbl)="zh") }
  OPTIONAL { ?item wdt:P131+ ?anc . ?anc rdfs:label ?ancLbl FILTER(LANG(?ancLbl)="zh") }
  OPTIONAL { ?item wdt:P131+ ?prov . ?prov wdt:P31 wd:Q1615742 .
             ?prov rdfs:label ?provLbl FILTER(LANG(?provLbl)="zh") }
  OPTIONAL { ?item wdt:P856 ?site }
  OPTIONAL { ?item wikibase:sitelinks ?sl }
  OPTIONAL { ?article schema:about ?item ; schema:isPartOf <https://zh.wikipedia.org/> ; schema:name ?zhTitle }
  SERVICE wikibase:label { bd:serviceParam wikibase:language "zh,en". }
} GROUP BY ?item ?itemLabel ?itemDescription ?coord ?sl ?zhTitle
"""


# --------------------------------------------------------------------------- #
# HTTP
# --------------------------------------------------------------------------- #
def _new_session():
    s = requests.Session()
    s.headers.update({"User-Agent": USER_AGENT, "Accept": "application/json"})
    return s


def http_get(session, url, params=None):
    """带 429/5xx 退避的 GET，返回 Response 或 None。"""
    last = None
    for attempt in range(MAX_RETRIES):
        try:
            resp = session.get(url, params=params, timeout=TIMEOUT)
            if resp.status_code == 200:
                return resp
            if resp.status_code == 429:
                wait = resp.headers.get("Retry-After")
                time.sleep(float(wait) if wait and wait.isdigit() else 5.0 * (attempt + 1))
                continue
            if 500 <= resp.status_code < 600:
                time.sleep(3.0 * (attempt + 1))
                continue
            sys.stderr.write("[warn] HTTP %s %s\n" % (resp.status_code, url))
            return resp
        except requests.RequestException as exc:
            last = exc
            sys.stderr.write("[warn] %s -> %s\n" % (type(exc).__name__, url))
            time.sleep(2.0 * (attempt + 1))
    if last:
        sys.stderr.write("[error] give up: %s\n" % last)
    return None


# --------------------------------------------------------------------------- #
# Stage 1: Wikidata
# --------------------------------------------------------------------------- #
def parse_point(wkt):
    """'Point(120.7 31.3)' -> (lon, lat)"""
    m = re.match(r"Point\(\s*(-?[\d.]+)\s+(-?[\d.]+)\s*\)", wkt or "")
    if not m:
        return None, None
    return float(m.group(1)), float(m.group(2))


def split_multi(value):
    if not value:
        return []
    seen, out = set(), []
    for part in value.split("|"):
        part = part.strip()
        if part and part not in seen:
            seen.add(part)
            out.append(part)
    return out


def stage_fetch_sparql(session):
    print("[1/3] Wikidata SPARQL 查询中（约 20-40 秒）...")
    resp = http_get(session, SPARQL_ENDPOINT, params={"query": SPARQL_QUERY, "format": "json"})
    if resp is None or not resp.ok:
        raise SystemExit("[fatal] SPARQL 请求失败，未生成任何数据（不编造数据）。")
    payload = resp.json()
    bindings = payload["results"]["bindings"]
    print("     返回 %d 行" % len(bindings))

    rows = {}
    for b in bindings:
        qid = b["item"]["value"].rsplit("/", 1)[-1]
        lon, lat = parse_point(b.get("coord", {}).get("value"))
        label = b.get("itemLabel", {}).get("value", "").strip()
        item = rows.setdefault(qid, {
            "qid": qid,
            "wd_url": b["item"]["value"],
            "label": label,
            "description": b.get("itemDescription", {}).get("value", "").strip(),
            "lon": lon,
            "lat": lat,
            "sitelinks": int(b["sl"]["value"]) if b.get("sl") else 0,
            "zhwiki_title": b.get("zhTitle", {}).get("value", "").strip(),
            "types": split_multi(b.get("types", {}).get("value")),
            "types_en": split_multi(b.get("typesEn", {}).get("value")),
            "admins": split_multi(b.get("admins", {}).get("value")),
            "ancestors": split_multi(b.get("ancestors", {}).get("value")),
            "provinces": split_multi(b.get("provinces", {}).get("value")),
            "websites": split_multi(b.get("websites", {}).get("value")),
        })
        # label 可能来自多语言标签回退，取第一个非 QID 形式的名字
        if not item["label"] or item["label"].startswith("Q"):
            if label and not label.startswith("Q"):
                item["label"] = label

    os.makedirs(RAW_DIR, exist_ok=True)
    with open(SPARQL_PATH, "w", encoding="utf-8", newline="\n") as fh:
        json.dump({
            "source": SPARQL_ENDPOINT,
            "query": SPARQL_QUERY.strip(),
            "fetched_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            "row_count": len(bindings),
            "items": list(rows.values()),
        }, fh, ensure_ascii=False, indent=1)
    print("     写入 %s（唯一条目 %d）" % (os.path.relpath(SPARQL_PATH, REPO_ROOT), len(rows)))
    return list(rows.values())


# --------------------------------------------------------------------------- #
# Stage 2: 维基百科补充（热度 + 简介 + 开放信息）
# --------------------------------------------------------------------------- #
MEDIA_PREFIXES = ("File:", "文件:", "Image:", "图像:", "檔案:", "档案:", "Category:", "分类:", "分類:")


def strip_wikitext(text):
    """把 wikitext 片段转成可读纯文本（够用于简介，不做完整解析）。

    顺序很关键：先去掉引用/注释/表格/文件链接，再剥模板和内部链接，
    否则 [[File:xxx.jpg|thumb|说明]] 会被简化成残留的说明文字，混进简介。
    """
    if not text:
        return ""
    s = text
    s = re.sub(r"<ref[^>]*/>", "", s, flags=re.I)
    s = re.sub(r"<ref[^>]*>.*?</ref>", "", s, flags=re.I | re.S)
    s = re.sub(r"<!--.*?-->", "", s, flags=re.S)

    # 小节标题可能与本段同行（==历史== 正文），先把等号对替换成标题文字
    s = re.sub(r"^\s*=+\s*([^=\n]+?)\s*=+", r"\1 ", s, flags=re.M)
    s = re.sub(r"\s*=+\s*([^=\n]+?)\s*=+\s*", r" \1 ", s) if s.count("==") else s

    # 文件/分类链接整段丢弃（含说明文字），必须在通用 [[...]] 处理之前
    media_alt = "|".join(re.escape(p) for p in MEDIA_PREFIXES)
    s = re.sub(r"\[\[(?:%s)[^\[\]]*(?:\[\[[^\[\]]*\]\][^\[\]]*)*\]\]" % media_alt, "", s, flags=re.I)

    # 去掉嵌套模板
    for _ in range(6):
        new = re.sub(r"\{\{[^{}]*\}\}", "", s)
        if new == s:
            break
        s = new
    s = re.sub(r"\{\|.*?\|\}", "", s, flags=re.S)          # 表格
    s = re.sub(r"\[\[(?:[^\[\]|]*\|)?([^\[\]]*)\]\]", r"\1", s)  # [[a|b]] -> b
    s = re.sub(r"\[https?://\S+\s+([^\]]*)\]", r"\1", s)   # 外链
    s = re.sub(r"'{2,}", "", s)                             # 粗体/斜体
    s = re.sub(r"<[^>]+>", "", s)
    # 小节标题（可能与本段同一行）只去掉等号，保留标题文字
    s = re.sub(r"^=+\s*", "", s, flags=re.M)
    s = re.sub(r"\s*=+\s*$", "", s, flags=re.M)
    # 残留的模板括号、列表符号
    s = re.sub(r"[{}]{2,}", "", s)
    s = re.sub(r"^[*#:]+\s*", "", s, flags=re.M)
    s = re.sub(r"[ \t]+", " ", s)
    return s.strip()


def extract_lead(source):
    """取正文首段（跳过信息框、表格、文件、章节标题等非正文行）。"""
    body = source or ""
    # 整体移除模板块（信息框常跨多行，单靠首行去除不够）
    body = _drop_balanced(body, "{{", "}}")
    body = _drop_balanced(body, "{|", "|}")
    # 章节标题整行删除，避免「历史沿革 ==」混进简介
    body = re.sub(r"^\s*=+.*?=+\s*$", "", body, flags=re.M)
    for para in re.split(r"\n\s*\n", body):
        para = para.strip()
        if not para or para.startswith(("[[File:", "[[文件:", "[[Image:", "[[Category:", "[[分类:", "[[分類:", "|", "*", "#")):
            continue
        text = strip_wikitext(para)
        text = re.sub(r"\s+", " ", text).strip()
        # 纯标题残留、过短的片段都不算简介
        text = re.sub(r"^[=\s]+|[=\s]+$", "", text)
        if len(text) >= 20:
            return text[:400]
    return ""


def _drop_balanced(text, open_tok, close_tok):
    """删除成对出现的块（可跨行），用于剥离 {{Infobox}} 与 {| 表格 |}。"""
    out, i, n = [], 0, len(text)
    while i < n:
        if text.startswith(open_tok, i):
            depth, j = 0, i
            while j < n:
                if text.startswith(open_tok, j):
                    depth += 1
                    j += len(open_tok)
                    continue
                if text.startswith(close_tok, j):
                    depth -= 1
                    j += len(close_tok)
                    if depth == 0:
                        break
                    continue
                j += 1
            i = j if depth == 0 else n
            continue
        out.append(text[i])
        i += 1
    return "".join(out)


def extract_infobox_params(source):
    """返回 dict：把 wikitext 中所有 {{Infobox ...}} 的参数名统一小写后合并。"""
    params = {}
    for m in re.finditer(r"\{\{\s*Infobox[^{}\n]*", source or "", re.I):
        start = m.start()
        depth, i = 0, start
        while i < len(source) - 1:
            if source[i:i + 2] == "{{":
                depth += 1
                i += 2
                continue
            if source[i:i + 2] == "}}":
                depth -= 1
                i += 2
                if depth == 0:
                    break
                continue
            i += 1
        block = source[start:i]
        body = block[2:-2] if block.endswith("}}") else block[2:]
        depth, cur, chunks = 0, "", []
        k = 0
        while k < len(body):
            two = body[k:k + 2]
            if two in ("{{", "[["):
                depth += 1
                cur += two
                k += 2
                continue
            if two in ("}}", "]]"):
                depth -= 1
                cur += two
                k += 2
                continue
            if body[k] == "|" and depth == 0:
                chunks.append(cur)
                cur = ""
                k += 1
                continue
            cur += body[k]
            k += 1
        chunks.append(cur)
        for chunk in chunks[1:]:
            if "=" in chunk:
                key, val = chunk.split("=", 1)
                key = key.strip().lower()
                val = strip_wikitext(val)
                val = re.sub(r"\s+", " ", val).strip()
                if key and val and key not in params:
                    params[key] = val
    return params


OPENING_KEYS = ("開放時間", "开放时间", "營業時間", "营业时间", "开放日期", "opening_hours", "open")
TICKET_KEYS = ("門票", "门票", "票价", "票價", "门票价格", "ticket", "price")

# 开放时间必须真的像个时间段，否则说明信息框把「开园日期」写进了同名字段
TIME_RANGE_RE = re.compile(
    r"(\d{1,2}\s*[:：]\s*\d{2}|\d{1,2}\s*[点时]\s*(半)?\s*[-–—~至到]|[上下]午\s*\d|全天|每日|周一|周二|周三|周四|周五|周六|周日|星期)",
    re.I,
)
# 只有年份/日期（如「1995年5月1日」「1908年」）属于建园日期，不是开放时间
DATE_ONLY_RE = re.compile(r"^\d{4}\s*年(?:[\d]{1,2}\s*月(?:[\d]{1,2}\s*日)?)?\s*$")


def looks_like_opening_hours(value):
    if not value:
        return False
    v = value.strip()
    if DATE_ONLY_RE.match(v):
        return False
    return bool(TIME_RANGE_RE.search(v))


def pick_first(params, keys, limit=120, validate=None):
    """按顺序找第一个符合 keys 且通过 validate 的参数值。"""
    def ok(val):
        if not val:
            return False
        return validate(val) if validate else True

    for key in keys:
        if key in params and ok(params[key]):
            return params[key][:limit]
    for key, val in params.items():
        if any(k in key for k in keys) and ok(val):
            return val[:limit]
    return ""


def fetch_pageviews(session, title):
    if not title:
        return None, 0
    resp = http_get(session, PAGEVIEWS_ENDPOINT.format(title=quote_title(title)))
    if resp is None or not resp.ok:
        return None, 0
    try:
        items = resp.json().get("items") or []
    except ValueError:
        return None, 0
    total = sum(int(i.get("views", 0)) for i in items)
    return total, len(items)


def quote_title(title):
    from urllib.parse import quote
    return quote(title.replace(" ", "_"), safe="")


def stage_enrich(session, items, refresh=False):
    done = {}
    if os.path.exists(ENRICH_PATH) and not refresh:
        try:
            with open(ENRICH_PATH, encoding="utf-8") as fh:
                done = {r["qid"]: r for r in json.load(fh).get("items", [])}
            print("     发现已有补充数据 %d 条，续跑" % len(done))
        except (ValueError, KeyError):
            done = {}

    todo = [it for it in items if it["qid"] not in done]
    print("[2/3] 维基百科补充：待处理 %d 条（已有 %d 条）" % (len(todo), len(done)))

    for idx, item in enumerate(todo, 1):
        title = item.get("zhwiki_title") or ""
        views, months = fetch_pageviews(session, title)
        time.sleep(REQUEST_DELAY)

        lead, opening, ticket = "", "", ""
        if title:
            resp = http_get(session, WIKITEXT_ENDPOINT.format(title=quote_title(title)))
            if resp is not None and resp.ok:
                try:
                    source = resp.json().get("source", "")
                except ValueError:
                    source = ""
                lead = extract_lead(source)
                params = extract_infobox_params(source)
                opening = pick_first(params, OPENING_KEYS, validate=looks_like_opening_hours)
                ticket = pick_first(params, TICKET_KEYS)
            time.sleep(REQUEST_DELAY)

        done[item["qid"]] = {
            "qid": item["qid"],
            "zhwiki_title": title,
            "pageviews_2025": views,
            "pageview_months": months,
            "lead": lead,
            "opening_hours": opening,
            "ticket": ticket,
        }
        if idx % 25 == 0 or idx == len(todo):
            _flush_enrich(done)
            print("     进度 %d/%d" % (idx, len(todo)))

    _flush_enrich(done)
    return done


def _flush_enrich(done):
    os.makedirs(RAW_DIR, exist_ok=True)
    with open(ENRICH_PATH, "w", encoding="utf-8", newline="\n") as fh:
        json.dump({
            "source": [WIKITEXT_ENDPOINT, PAGEVIEWS_ENDPOINT],
            "fetched_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            "items": list(done.values()),
        }, fh, ensure_ascii=False, indent=1)


# --------------------------------------------------------------------------- #
# Stage 3: 构建 CSV
# --------------------------------------------------------------------------- #
def popularity_bucket(views, sitelinks):
    """由浏览量 + 跨语言条目数合成 0-100 的「热度分」（派生指标，非用户评分）。"""
    if views is None:
        views = 0
    # 对浏览量取对数后归一，再与 sitelinks 线性混合
    import math
    v = math.log10(views + 1) / 6.0          # 10^6 次/年 -> 1.0
    s = min(sitelinks, 60) / 60.0
    score = 0.7 * min(v, 1.0) + 0.3 * s
    return round(score * 100, 1)


def primary_type(types, types_en=None):
    """优先中文类别；中文为空时退回英文标签，避免 category 大面积为空。"""
    for t in types or []:
        if t and not t.startswith("Q"):
            return t
    for t in types_en or []:
        if t and not t.startswith("Q"):
            return t
    return ""


MUNICIPALITIES = ("北京市", "上海市", "天津市", "重庆市")
PROV_SUFFIX = ("省", "自治区", "特别行政区", "特別行政區")
SAR_LABELS = ("香港", "香港特別行政區", "香港特别行政区", "澳门", "澳門", "澳門特別行政區",
              "澳门特别行政区", "臺灣", "台湾", "臺灣省", "台湾省")


def choose_city(item):
    """地级行政区：优先 admins 里的市/自治州/地区/盟，其次直辖市，最后退回最细一级。"""
    admins = [a for a in item.get("admins", []) if a]
    for a in admins:
        if a in MUNICIPALITIES:
            return a
        if a.endswith(("市", "自治州", "地区", "盟")):
            return a
    for a in item.get("ancestors", []):
        if a in MUNICIPALITIES:
            return a
    for a in admins:
        if a not in ("中华人民共和国", "中国"):
            return a
    return ""


def choose_province(item):
    """省级行政区：从 P131 祖先链里找「省/自治区/特别行政区」或直辖市。

    早期只查 P131+ 且限定 P31=Q1615742（即「省」这一级行政区），
    对直辖市与香港/澳门几乎全丢，故改为扫描完整祖先链 + 兜底特例。
    """
    pool = list(item.get("provinces", [])) + list(item.get("ancestors", []))
    for p in pool:
        if p.endswith(PROV_SUFFIX):
            return p
    for p in pool:
        if p in MUNICIPALITIES:
            return p
    for p in pool:
        if p in SAR_LABELS:
            return p
    for p in pool:
        if p in ("香港", "澳門", "澳门", "臺灣", "台湾"):
            return p
    return ""


def clean_summary(text):
    """对已落盘的 lead 再做一遍清洗：历史版本存下的脏文本可在 build 阶段修正。"""
    if not text:
        return ""
    s = strip_wikitext(text)
    # 去掉行首残留的孤立括号与分隔符
    s = re.sub(r"^[\s{}\[\]|=,，、;；]+", "", s)
    s = re.sub(r"\s+", " ", s).strip()
    return s[:400]


def reject_reason(item, province, city, category):
    """返回丢弃原因；None 表示保留。所有规则都记录在 meta 里，不静默删数据。"""
    lon, lat = item["lon"], item["lat"]
    if lon is None or lat is None:
        return "no_coord"
    lon_min, lat_min, lon_max, lat_max = CHINA_BBOX
    if not (lon_min <= lon <= lon_max and lat_min <= lat <= lat_max):
        # 典型情况：迪士尼/环球影城的同名游乐设施被链接到境外坐标
        return "outside_china_bbox"
    name = (item.get("label") or "").strip()
    if not name or name == item["qid"] or name.startswith("Q") and name[1:].isdigit():
        return "no_label"
    if not category and not province and not city:
        # 无类别、无所属行政区的条目基本是园区内的单个游乐设施（过山车等），
        # 不属于「旅游景区」，也拼不出推荐所需的城市信息
        return "ride_without_region"
    return None


def build_csv(items, enrich):
    rows = []
    rejected = {}
    for item in items:
        e = enrich.get(item["qid"], {})
        lon, lat = item["lon"], item["lat"]
        views = e.get("pageviews_2025")
        province = choose_province(item)
        city = choose_city(item)
        category = primary_type(item.get("types", []), item.get("types_en", []))

        reason = reject_reason(item, province, city, category)
        if reason:
            rejected.setdefault(reason, []).append(item["qid"])
            continue

        # 直辖市的 city 与 province 同为市名，属正常；普通省份若两者相同，
        # 说明没解析到地级市，此时留空比把省名塞进 city 更诚实（避免下游按城市过滤出错）
        if city and city == province and province not in MUNICIPALITIES:
            city = ""
        rows.append({
            "qid": item["qid"],
            "name": item["label"].strip(),
            "name_en": "",
            "province": province,
            "city": city,
            "longitude": "%.6f" % lon,
            "latitude": "%.6f" % lat,
            "category": category,
            "tags": ";".join(item.get("types", [])[:4]),
            "opening_hours": e.get("opening_hours", ""),
            "ticket": e.get("ticket", ""),
            "pageviews_2025": "" if views is None else views,
            "sitelinks": item.get("sitelinks", 0),
            "popularity_score": popularity_bucket(views, item.get("sitelinks", 0)),
            "summary": clean_summary(e.get("lead", "")),
            "website": ";".join(item.get("websites", [])[:2]),
            "wikidata": item["qid"],
            "wikipedia_zh": e.get("zhwiki_title", ""),
        })

    # 去重：同一 qid 只保留一行；同名同坐标的视为重复
    uniq, seen = [], set()
    for r in rows:
        key = (r["qid"],) if r["qid"] else (r["name"], r["longitude"], r["latitude"])
        if key in seen:
            continue
        seen.add(key)
        uniq.append(r)

    uniq.sort(key=lambda r: (-float(r["popularity_score"] or 0), r["qid"]))
    os.makedirs(RAW_DIR, exist_ok=True)
    fields = list(uniq[0].keys()) if uniq else []
    with open(CSV_PATH, "w", encoding="utf-8", newline="") as fh:
        writer = csv.DictWriter(fh, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(uniq)
    return uniq, fields, rejected


def write_meta(items, enrich, rows, rejected):
    def filled(field):
        return sum(1 for r in rows if r.get(field) not in ("", None))

    meta = {
        "generated_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "sources": {
            "attraction_list": {
                "name": "Wikidata SPARQL",
                "endpoint": SPARQL_ENDPOINT,
                "license": "CC0 1.0",
                "file": "data/raw/attractions_sparql.json",
            },
            "popularity": {
                "name": "Wikimedia Pageviews API",
                "endpoint": PAGEVIEWS_ENDPOINT,
                "window": "2025-01-01 ~ 2025-12-01 (monthly)",
                "license": "CC0 1.0",
                "file": "data/raw/attractions_enrich.json",
            },
            "descriptions": {
                "name": "Chinese Wikipedia via Wikimedia Core REST API",
                "endpoint": WIKITEXT_ENDPOINT,
                "license": "CC BY-SA 4.0",
                "file": "data/raw/attractions_enrich.json",
            },
        },
        "counts": {
            "sparql_items": len(items),
            "enriched_items": len(enrich),
            "csv_rows": len(rows),
            "rejected_items": sum(len(v) for v in rejected.values()),
        },
        "rejected": {
            reason: {"count": len(qids), "sample_qids": qids[:10]}
            for reason, qids in sorted(rejected.items())
        },
        "reject_rules": {
            "no_coord": "Wikidata 无 P625 坐标，无法参与路网距离计算",
            "outside_china_bbox": "坐标不在中国外接框内（多为境外同名游乐设施），剔除以免污染城市字段",
            "no_label": "无中文/英文标签或标签退化为 QID",
            "ride_without_region": "无类别且无所属行政区，通常是园区内单个游乐设施而非独立景区",
        },
        "field_fill_rate": {
            f: {"filled": filled(f), "total": len(rows)}
            for f in ("name", "province", "city", "longitude", "latitude", "category",
                      "opening_hours", "ticket", "pageviews_2025", "summary", "website")
        },
        "known_gaps": [
            "用户评分（rating）无法从开放数据获取，故不设该字段，不臆造数值。",
            "popularity_score 为浏览量 + 跨语言条目数合成的派生热度指标，非用户评分。",
            "opening_hours / ticket 仅当维基条目信息框含对应字段时才有值，覆盖率低属正常。",
            "summary 取自中文维基首段，缺失时为空，不做生成式补全。",
        ],
    }
    with open(META_PATH, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(meta, fh, ensure_ascii=False, indent=2)
    return meta


# --------------------------------------------------------------------------- #
# 入口
# --------------------------------------------------------------------------- #
def load_sparql():
    if not os.path.exists(SPARQL_PATH):
        raise SystemExit("[fatal] 缺少 %s，请先运行 fetch" % SPARQL_PATH)
    with open(SPARQL_PATH, encoding="utf-8") as fh:
        return json.load(fh)["items"]


def load_enrich():
    if not os.path.exists(ENRICH_PATH):
        print("[warn] 缺少补充数据，将以空值构建 CSV")
        return {}
    with open(ENRICH_PATH, encoding="utf-8") as fh:
        return {r["qid"]: r for r in json.load(fh).get("items", [])}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["fetch", "build", "all"])
    ap.add_argument("--limit", type=int, default=0, help="调试用：仅处理前 N 条")
    ap.add_argument("--refresh-enrich", action="store_true",
                    help="忽略已有的 attractions_enrich.json，全量重抓补充数据（改了解析规则时用）")
    args = ap.parse_args()

    os.makedirs(RAW_DIR, exist_ok=True)

    if args.command in ("fetch", "all"):
        session = _new_session()
        items = stage_fetch_sparql(session)
        if args.limit:
            items = items[: args.limit]
        enrich = stage_enrich(session, items, refresh=args.refresh_enrich)
    else:
        items = load_sparql()
        enrich = load_enrich()

    rows, fields, rejected = build_csv(items, enrich)
    meta = write_meta(items, enrich, rows, rejected)

    print("[3/3] 生成 %s：%d 行，%d 列" % (os.path.relpath(CSV_PATH, REPO_ROOT), len(rows), len(fields)))
    if rejected:
        total = sum(len(v) for v in rejected.values())
        print("     剔除 %d 条原始条目：" % total)
        for reason, qids in sorted(rejected.items()):
            print("       %-20s %d" % (reason, len(qids)))
    print("     字段填充率：")
    for name, stat in meta["field_fill_rate"].items():
        pct = 100.0 * stat["filled"] / stat["total"] if stat["total"] else 0
        print("       %-16s %4d/%-4d %5.1f%%" % (name, stat["filled"], stat["total"], pct))
    return 0


if __name__ == "__main__":
    sys.exit(main())
