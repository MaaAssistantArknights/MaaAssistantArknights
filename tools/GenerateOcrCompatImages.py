# -*- coding: utf-8 -*-
"""生成 OCR 显卡/驱动兼容性测试用的确定性静态图片与用例清单。

输出位于 resource/ocr_compat/，包含 1280x720 RGB PNG 与 cases.json。
全部样本均为横排文字（不涉及竖排/旋转矫正），分为两部分：
  1. 全服通用结构用例（英数字，主模型与韩服模型字典共通）：
     - WordOcr 多行批量识别（>6 行触发 rec 分批与批内补边）
     - WordOcr 多尺度 ROI 连续切换（触发 det 动态 32 像素对齐尺寸变化）
     - WordOcr 超长单行动态宽度（>320）与短词
     - CharOcr（ASCII/数字）常规带检测与 without_det 纯 rec 路径
     - 纯黑无字图（验证无误检与异常得分）
  2. 各客户端专属语种用例（含常规多行与低对比度样本，仅在对应客户端下执行）：
     - Official / Bilibili: word_cn（简体中文）
     - txwy: word_tw（繁体中文）
     - YoStarEN: word_en（英文）
     - YoStarJP: word_jp（日文）
     - YoStarKR: word_kr（韩文，配合韩服独立 rec 模型）

用法::
    python tools/GenerateOcrCompatImages.py
"""

import json
import pathlib
from PIL import Image, ImageDraw, ImageFont

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "resource" / "ocr_compat"
WIDTH, HEIGHT = 1280, 720
FONTS_DIR = pathlib.Path(r"C:\Windows\Fonts")


def load_font(candidates: list[str], size: int) -> ImageFont.FreeTypeFont:
    for name in candidates:
        path = FONTS_DIR / name
        if path.exists():
            return ImageFont.truetype(str(path), size=size)
    raise FileNotFoundError(f"None of fonts found in {FONTS_DIR}: {candidates}")


def new_canvas(bg=(24, 28, 34)) -> Image.Image:
    return Image.new("RGB", (WIDTH, HEIGHT), bg)


def draw_panel(
    draw: ImageDraw.ImageDraw, rect, fill=(38, 44, 54), outline=(72, 82, 96)
):
    x, y, w, h = rect
    draw.rectangle([x, y, x + w - 1, y + h - 1], fill=fill, outline=outline, width=1)


def generate_common_multiline():
    img = new_canvas((22, 26, 32))
    draw = ImageDraw.Draw(img)
    font = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 30)

    lines = [
        ("START-MISSION", (245, 248, 252), (34, 40, 50)),
        ("AUTO-DEPLOY", (245, 248, 252), (34, 40, 50)),
        ("SANITY-135/135", (245, 248, 252), (34, 40, 50)),
        ("SENIOR-OPERATOR", (245, 248, 252), (34, 40, 50)),
        ("RHODES-ISLAND", (245, 248, 252), (34, 40, 50)),
        ("STAGE-01-07", (255, 224, 130), (34, 40, 50)),
        ("COMBAT-READY-2026", (30, 34, 40), (226, 232, 240)),
        ("LMD-52000-ORUNDUM-1800", (30, 34, 40), (226, 232, 240)),
    ]

    y = 48
    for text, fg, bg in lines:
        draw_panel(draw, (80, y, 760, 62), fill=bg, outline=(90, 100, 114))
        draw.text((104, y + 14), text, font=font, fill=fg)
        y += 78

    img.save(OUT_DIR / "common_multiline.png", optimize=True)


def generate_common_roi_switch():
    img = new_canvas((20, 24, 30))
    draw = ImageDraw.Draw(img)
    font_md = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 32)
    font_strip = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 26)
    font_sm = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 32)

    # 中等 ROI: [80, 80, 480, 160]
    draw_panel(draw, (80, 80, 480, 160), fill=(36, 42, 52))
    draw.text((108, 102), "EPISODE-01-07", font=font_md, fill=(244, 247, 250))
    draw.text((108, 164), "SANITY-COST-06", font=font_md, fill=(244, 247, 250))

    # 细长横条 ROI: [80, 312, 800, 56]
    draw_panel(draw, (80, 312, 800, 56), fill=(36, 42, 52))
    draw.text(
        (104, 326),
        "AUTO-DEPLOY-COMPATIBILITY-TEST-2026",
        font=font_strip,
        fill=(244, 247, 250),
    )

    # 小尺寸 ROI: [80, 456, 160, 64]
    draw_panel(draw, (80, 456, 160, 64), fill=(36, 42, 52))
    draw.text((134, 470), "OK", font=font_sm, fill=(244, 247, 250))

    img.save(OUT_DIR / "common_roi_switch.png", optimize=True)


def generate_common_long_and_short():
    img = new_canvas((24, 28, 34))
    draw = ImageDraw.Draw(img)
    font_long = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 24)
    font_short = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 36)

    # 超长单行，触发 rec 动态宽度显著大于 320
    draw_panel(draw, (40, 110, 1200, 68), fill=(36, 42, 52))
    draw.text(
        (58, 130),
        "RHODES-ISLAND-AUTO-DEPLOY-COMPAT-CHECK-ABCDEFGHIJKLMNOPQRSTUVWXYZ-0123456789",
        font=font_long,
        fill=(245, 248, 252),
    )

    # 竖直分行排布，避免同行 y 坐标 1px 波动导致检测框排序不稳定
    draw_panel(draw, (40, 240, 260, 74), fill=(36, 42, 52))
    draw.text((76, 256), "CONFIRM", font=font_short, fill=(245, 248, 252))

    draw_panel(draw, (40, 340, 160, 74), fill=(36, 42, 52))
    draw.text((92, 356), "OK", font=font_short, fill=(245, 248, 252))

    draw_panel(draw, (40, 440, 160, 74), fill=(36, 42, 52))
    draw.text((96, 456), "99", font=font_short, fill=(245, 248, 252))

    img.save(OUT_DIR / "common_long_and_short.png", optimize=True)


def generate_char_ascii():
    img = new_canvas((22, 26, 32))
    draw = ImageDraw.Draw(img)
    font_det = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 34)
    font_rec = load_font(["arialbd.ttf", "segoeuib.ttf", "arial.ttf"], 32)

    # CharOcr 带检测 ROI: [80, 80, 640, 240]
    draw_panel(draw, (80, 80, 640, 240), fill=(34, 40, 50))
    draw.text((112, 102), "1-7", font=font_det, fill=(245, 248, 252))
    draw.text((112, 174), "135/135", font=font_det, fill=(245, 248, 252))
    draw.text((112, 246), "LS-6 CE-6 AP-5", font=font_det, fill=(245, 248, 252))

    # CharOcr without_det 精准单行裁切 ROI: [80, 420, 320, 52]
    draw_panel(draw, (80, 420, 320, 52), fill=(34, 40, 50), outline=(34, 40, 50))
    draw.text((96, 428), "EX-8 04:20 99/135", font=font_rec, fill=(245, 248, 252))

    img.save(OUT_DIR / "char_ascii.png", optimize=True)


def generate_empty_noise():
    # 构造纯黑无字背景：det 检出 0 框后 FastDeploy 会整图送 rec，纯色可确保模型稳定输出空串
    img = Image.new("RGB", (WIDTH, HEIGHT), (0, 0, 0))
    img.save(OUT_DIR / "empty_noise.png", optimize=True)


def generate_client_panel(
    filename: str,
    font_candidates: list[str],
    normal_lines: list[str],
    low_contrast_lines: list[tuple[str, tuple[int, int, int], tuple[int, int, int]]],
    long_line: str | None = None,
):
    img = new_canvas((22, 26, 32))
    draw = ImageDraw.Draw(img)
    font = load_font(font_candidates, 30)
    font_lc = load_font(font_candidates, 24)
    font_long = load_font(font_candidates, 24)

    y = 40
    for text in normal_lines:
        draw_panel(draw, (60, y, 760, 60), fill=(34, 40, 50), outline=(90, 100, 114))
        draw.text((88, y + 10), text, font=font, fill=(245, 248, 252))
        y += 74

    if long_line:
        draw_panel(draw, (60, y, 1160, 60), fill=(34, 40, 50), outline=(90, 100, 114))
        draw.text((84, y + 14), long_line, font=font_long, fill=(245, 248, 252))
        y += 74

    for text, fg, bg in low_contrast_lines:
        draw_panel(draw, (60, y, 760, 68), fill=bg, outline=(120, 128, 138))
        draw.text((88, y + 18), text, font=font_lc, fill=fg)
        y += 82

    img.save(OUT_DIR / filename, optimize=True)


def generate_client_images():
    # 简体中文 (Official / Bilibili)
    generate_client_panel(
        "client_cn.png",
        ["Noto Sans SC Medium (TrueType).otf", "msyhbd.ttc", "msyh.ttc"],
        [
            "开始行动",
            "代理指挥",
            "理智 135/135",
            "公招标签 高级资深干员",
            "罗德岛基建排班完成",
        ],
        [
            ("任务列表 每日任务已完成", (112, 120, 130), (214, 220, 228)),
            ("基建副手 信赖触摸 200%", (138, 146, 158), (46, 52, 62)),
        ],
    )

    # 繁体中文 (txwy)
    generate_client_panel(
        "client_tw.png",
        ["msjhbd.ttc", "msjh.ttc", "Noto Sans SC Medium (TrueType).otf"],
        [
            "開始行動",
            "代理指揮",
            "理智 135/135",
            "公開招募 資深幹員",
            "羅德島基建排班完成",
        ],
        [
            ("任務列表 每日任務已完成", (112, 120, 130), (214, 220, 228)),
            ("基建副手 信賴觸摸 200%", (138, 146, 158), (46, 52, 62)),
        ],
    )

    # 英文 (YoStarEN)
    generate_client_panel(
        "client_en.png",
        ["arialbd.ttf", "segoeuib.ttf", "arial.ttf"],
        [
            "Start Mission",
            "Auto Deploy",
            "Sanity 135/135",
            "Top Operator Recruitment",
            "Rhodes Island Base Shift",
        ],
        [
            ("Daily Mission Rewards Ready", (112, 120, 130), (214, 220, 228)),
            ("Control Center Trust 200%", (138, 146, 158), (46, 52, 62)),
        ],
    )

    # 日文 (YoStarJP)
    generate_client_panel(
        "client_jp.png",
        ["YuGothB.ttc", "YuGothM.ttc", "meiryo.ttc"],
        [
            "作戦開始",
            "自動指揮",
            "理性 135/135",
            "公開求人 上級エリート",
            "ロドス基地シフト完了",
        ],
        [
            ("任務一覧 デイリー任務完了", (112, 120, 130), (214, 220, 228)),
            ("基地秘書 信頼度タッチ 200%", (138, 146, 158), (46, 52, 62)),
        ],
    )

    # 韩文 (YoStarKR)
    generate_client_panel(
        "client_kr.png",
        ["malgunbd.ttf", "malgun.ttf"],
        [
            "작전 개시",
            "자동 지휘",
            "이성 135/135",
            "공개 모집 고급 특별채용",
            "로도스 아일랜드 기반시설",
        ],
        [
            ("일일 임무 완료 보상 수령", (112, 120, 130), (214, 220, 228)),
        ],
        long_line="로도스 아일랜드 자동 전투 시스템 호환성 테스트 진행중 2026",
    )


def write_manifest():
    manifest = {
        "version": 2,
        "cases": [
            {
                "id": "word_multiline",
                "clients": ["all"],
                "image": "ocr_compat/common_multiline.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "START-MISSION",
                    "AUTO-DEPLOY",
                    "SANITY-135/135",
                    "SENIOR-OPERATOR",
                    "RHODES-ISLAND",
                    "STAGE-01-07",
                    "COMBAT-READY-2026",
                    "LMD-52000-ORUNDUM-1800",
                ],
            },
            {
                "id": "word_roi_medium",
                "clients": ["all"],
                "image": "ocr_compat/common_roi_switch.png",
                "roi": [80, 80, 480, 160],
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "EPISODE-01-07",
                    "SANITY-COST-06",
                ],
            },
            {
                "id": "word_roi_strip",
                "clients": ["all"],
                "image": "ocr_compat/common_roi_switch.png",
                "roi": [80, 312, 800, 56],
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "AUTO-DEPLOY-COMPATIBILITY-TEST-2026",
                ],
            },
            {
                "id": "word_roi_small",
                "clients": ["all"],
                "image": "ocr_compat/common_roi_switch.png",
                "roi": [80, 456, 160, 64],
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "OK",
                ],
            },
            {
                "id": "word_long_and_short",
                "clients": ["all"],
                "image": "ocr_compat/common_long_and_short.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "RHODES-ISLAND-AUTO-DEPLOY-COMPAT-CHECK-ABCDEFGHIJKLMNOPQRSTUVWXYZ-0123456789",
                    "CONFIRM",
                    "OK",
                    "99",
                ],
            },
            {
                "id": "word_cn",
                "clients": ["Official", "Bilibili"],
                "image": "ocr_compat/client_cn.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.75,
                "expected_texts": [
                    "开始行动",
                    "代理指挥",
                    "理智 135/135",
                    "公招标签 高级资深干员",
                    "罗德岛基建排班完成",
                    "任务列表 每日任务已完成",
                    "基建副手 信赖触摸 200%",
                ],
            },
            {
                "id": "word_tw",
                "clients": ["txwy"],
                "image": "ocr_compat/client_tw.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.75,
                "expected_texts": [
                    "開始行動",
                    "代理指揮",
                    "理智 135/135",
                    "公開招募 資深幹員",
                    "羅德島基建排班完成",
                    "任務列表 每日任務已完成",
                    "基建副手 信賴觸摸 200%",
                ],
            },
            {
                "id": "word_en",
                "clients": ["YoStarEN"],
                "image": "ocr_compat/client_en.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.75,
                "expected_texts": [
                    "Start Mission",
                    "Auto Deploy",
                    "Sanity 135/135",
                    "Top Operator Recruitment",
                    "Rhodes Island Base Shift",
                    "Daily Mission Rewards Ready",
                    "Control Center Trust 200%",
                ],
            },
            {
                "id": "word_jp",
                "clients": ["YoStarJP"],
                "image": "ocr_compat/client_jp.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.75,
                "expected_texts": [
                    "作戦開始",
                    "自動指揮",
                    "理性 135/135",
                    "公開求人 上級エリート",
                    "ロドス基地シフト完了",
                    "任務一覧 デイリー任務完了",
                    "基地秘書 信頼度タッチ 200%",
                ],
            },
            {
                "id": "word_kr",
                "clients": ["YoStarKR"],
                "image": "ocr_compat/client_kr.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.75,
                "expected_texts": [
                    "작전 개시",
                    "자동 지휘",
                    "이성 135/135",
                    "공개 모집 고급 특별채용",
                    "로도스 아일랜드 기반시설",
                    "로도스 아일랜드 자동 전투 시스템 호환성 테스트 진행중 2026",
                    "일일 임무 완료 보상 수령",
                ],
            },
            {
                "id": "char_det",
                "clients": ["all"],
                "image": "ocr_compat/char_ascii.png",
                "roi": [80, 80, 640, 240],
                "use_char_model": True,
                "without_det": False,
                "min_score": 0.80,
                "expected_texts": [
                    "1-7",
                    "135/135",
                    "LS-6 CE-6 AP-5",
                ],
            },
            {
                "id": "char_rec_only",
                "clients": ["all"],
                "image": "ocr_compat/char_ascii.png",
                "roi": [80, 420, 320, 52],
                "use_char_model": True,
                "without_det": True,
                "min_score": 0.80,
                "expected_texts": [
                    "EX-8 04:20 99/135",
                ],
            },
            {
                "id": "empty_noise",
                "clients": ["all"],
                "image": "ocr_compat/empty_noise.png",
                "use_char_model": False,
                "without_det": False,
                "min_score": 0.0,
                "expected_texts": [],
            },
        ],
    }

    (OUT_DIR / "cases.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=4) + "\n",
        encoding="utf-8",
        newline="\n",
    )


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for old_png in OUT_DIR.glob("*.png"):
        old_png.unlink()
    generate_common_multiline()
    generate_common_roi_switch()
    generate_common_long_and_short()
    generate_char_ascii()
    generate_empty_noise()
    generate_client_images()
    write_manifest()
    total_kb = sum(p.stat().st_size for p in OUT_DIR.glob("*.png")) / 1024
    print(f"Generated OCR compat suite in {OUT_DIR} ({total_kb:.1f} KiB PNG total)")


if __name__ == "__main__":
    main()
