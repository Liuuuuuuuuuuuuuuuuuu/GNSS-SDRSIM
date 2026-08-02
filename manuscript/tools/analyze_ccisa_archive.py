#!/usr/bin/env python3
"""Extract reproducible structural statistics from local CCISA article PDFs."""

from __future__ import annotations

import csv
import json
import re
import statistics
import subprocess
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ARCHIVE = ROOT / "Archives"
OUT = ROOT / "manuscript" / "analysis"


def run(*args: str) -> str:
    return subprocess.run(
        args, check=True, capture_output=True, text=True, errors="replace"
    ).stdout


def pages(path: Path) -> int:
    text = run("pdfinfo", str(path))
    match = re.search(r"^Pages:\s+(\d+)", text, re.M)
    if not match:
        raise ValueError(f"no page count: {path}")
    return int(match.group(1))


def year_of(path: Path) -> int:
    match = re.search(r"\((20\d{2})\)", str(path.parent))
    if not match:
        raise ValueError(f"no year: {path}")
    return int(match.group(1))


def count_refs(text: str) -> int:
    tail = re.split(r"參考文獻|References", text, flags=re.I)[-1]
    labels = {int(x) for x in re.findall(r"(?m)^\s*\[(\d{1,3})\]", tail)}
    return max(labels) if labels else 0


def count_captions(text: str, chinese: str, english: str) -> int:
    """Count unique numbered captions instead of every in-text mention."""
    labels = set()
    for match in re.finditer(
        fr"(?mi)^\s*(?:{chinese}\s*([一二三四五六七八九十百\d]+)"
        fr"|{english}\s*([0-9]+))\s*[:：.]?",
        text,
    ):
        labels.add((chinese, (match.group(1) or match.group(2)).lower()))
    return len(labels)


def abstract_chars(text: str) -> int:
    match = re.search(
        r"摘要\s*(.*?)(?:關鍵詞|關鍵字|Abstract)", text, re.S | re.I
    )
    if not match:
        return 0
    value = re.sub(r"\s+", "", match.group(1))
    return len(value)


def classify(text: str, path: Path) -> str:
    if "論文摘要" in path.name:
        return "annual_abstract_collection"
    if re.search(r"研究方法|實驗|系統實作|Proposed|Methodology|Evaluation", text, re.I):
        return "empirical_or_system"
    if re.search(r"綜論|overview|survey|文獻回顧", text, re.I):
        return "survey_or_review"
    return "other"


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    pdfs = sorted(
        p for p in ARCHIVE.glob("Vol*/*.pdf")
        if p.is_file()
    )
    rows = []
    texts = OUT / "texts"
    texts.mkdir(exist_ok=True)
    for index, path in enumerate(pdfs, 1):
        text = run("pdftotext", "-layout", str(path), "-")
        text_path = texts / f"{index:03d}.txt"
        text_path.write_text(text)
        row = {
            "id": index,
            "year": year_of(path),
            "file": str(path.relative_to(ROOT)),
            "pages": pages(path),
            "characters_no_space": len(re.sub(r"\s+", "", text)),
            "abstract_chars": abstract_chars(text),
            "references": count_refs(text),
            "figures": count_captions(text, "圖", "Figure"),
            "tables": count_captions(text, "表", "Table"),
            "has_english_abstract": bool(re.search(r"\bAbstract\b", text)),
            "has_keywords": bool(re.search(r"關鍵詞|關鍵字|\bKeywords?\b", text, re.I)),
            "has_related_work": bool(re.search(r"文獻探討|相關研究|Related Work", text, re.I)),
            "has_method": bool(re.search(r"研究方法|系統架構|Proposed|Methodology", text, re.I)),
            "has_experiment": bool(re.search(r"實驗|研究結果|Evaluation|Results", text, re.I)),
            "has_conclusion": bool(re.search(r"結論|結語|Conclusion", text, re.I)),
            "has_biography": bool(re.search(r"作者簡介|Biography", text, re.I)),
            "has_threat_model": bool(re.search(r"威脅模型|攻擊者模型|Threat Model", text, re.I)),
            "has_limitations": bool(re.search(r"研究限制|限制與未來|Limitations?", text, re.I)),
            "has_reproducibility": bool(re.search(r"可重現|reproducib", text, re.I)),
            "has_baseline": bool(re.search(r"基準方法|基線|baseline", text, re.I)),
            "has_environment": bool(re.search(r"實驗環境|環境配置|Experimental Setup", text, re.I)),
            "has_metrics": bool(re.search(
                r"評估指標|準確率|精確率|召回率|F1|latency|throughput|accuracy|precision|recall",
                text,
                re.I,
            )),
            "abstract_has_number": bool(
                re.search(r"\d", re.search(
                    r"(?:摘要|Abstract)\s*(.*?)(?:關鍵詞|關鍵字|Keywords)",
                    text,
                    re.S | re.I,
                ).group(1))
                if re.search(
                    r"(?:摘要|Abstract)\s*(.*?)(?:關鍵詞|關鍵字|Keywords)",
                    text,
                    re.S | re.I,
                )
                else False
            ),
            "class": classify(text, path),
        }
        rows.append(row)

    fields = list(rows[0])
    with (OUT / "article_metrics.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)

    def describe(values: list[int]) -> dict:
        return {
            "n": len(values),
            "min": min(values),
            "median": statistics.median(values),
            "mean": statistics.mean(values),
            "max": max(values),
        }

    by_year = defaultdict(list)
    for row in rows:
        by_year[row["year"]].append(row)
    feature_keys = (
        "has_english_abstract", "has_keywords", "has_related_work",
        "has_method", "has_experiment", "has_conclusion", "has_biography",
        "has_threat_model", "has_limitations", "has_reproducibility",
        "has_baseline", "has_environment", "has_metrics",
        "abstract_has_number",
    )

    def rates(items: list[dict]) -> dict:
        return {
            key: sum(bool(r[key]) for r in items) / len(items)
            for key in feature_keys
        }

    recent_empirical = [
        r for r in rows
        if r["year"] >= 2024 and r["class"] == "empirical_or_system"
    ]
    summary = {
        "article_count": len(rows),
        "years": sorted(by_year),
        "pages_all": describe([r["pages"] for r in rows]),
        "references_all_nonzero": describe(
            [r["references"] for r in rows if r["references"]]
        ),
        "abstract_chars_nonzero": describe(
            [r["abstract_chars"] for r in rows if r["abstract_chars"]]
        ),
        "figures_all": describe([r["figures"] for r in rows]),
        "tables_all": describe([r["tables"] for r in rows]),
        "class_counts": Counter(r["class"] for r in rows),
        "feature_rates": rates(rows),
        "recent_empirical_2024_2026": {
            "n": len(recent_empirical),
            "pages": describe([r["pages"] for r in recent_empirical]),
            "references": describe([r["references"] for r in recent_empirical]),
            "figures": describe([r["figures"] for r in recent_empirical]),
            "tables": describe([r["tables"] for r in recent_empirical]),
            "feature_rates": rates(recent_empirical),
        },
        "by_year": {
            str(year): {
                "n": len(items),
                "pages": describe([r["pages"] for r in items]),
                "references_nonzero": (
                    describe([r["references"] for r in items if r["references"]])
                    if any(r["references"] for r in items) else None
                ),
                "empirical_or_system": sum(
                    r["class"] == "empirical_or_system" for r in items
                ),
            }
            for year, items in sorted(by_year.items())
        },
    }
    (OUT / "archive_summary.json").write_text(
        json.dumps(summary, ensure_ascii=False, indent=2, default=dict) + "\n"
    )
    print(json.dumps(summary, ensure_ascii=False, indent=2, default=dict))


if __name__ == "__main__":
    main()
