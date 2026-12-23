---
name: template-craft
description: 制作与调整 MAA 任务的识别资源：截模板图/抠模板、定位 roi/定坐标/量坐标、取色定 ColorMatch 类参数的阈值、调 maskRange/mask_ranges/掩码范围。用户提到截模板/裁模板/模板图、roi 坐标、取色、ColorMatch、给新活动或新界面做图像适配，或点名 ImageCropper/MaskRangeTool 时使用，即使用户没有明确说出工具名。
---

# 模板与识别资源制作（ImageCropper / MaskRangeTool）

- `tools/ImageCropper/`（截模板/定 roi/取色）：agent 用 CLI `cli.py`（无头）；GUI `main.py` 留给人拖框。
- `tools/MaskRangeTool/`（maskRange 调参，LUV/HSV/RGB）：直接 `import mask_utils` 调函数。
- CLI 子命令速查与 GUI 连设备/截 PC 窗口（需人操作）见 `tools/ImageCropper/README.md`；无头调用只需 opencv-python 与 numpy（MaskRangeTool 另需 matplotlib），MaaFw 仅 GUI 连设备用，依赖各见工具目录 `requirements.txt`。

## 坐标系（先于一切）

- CLI 所有坐标基于 ｢等比标准化到短边 720｣ 的图像，与 GUI 框选、MAA 运行时 roi 同一空间；对裁剪产物等小图二次 grid/crop 必须 `--raw`（否则被放大、坐标系改变）。注意源图宽高比非 16:9 时（如 4:3 窗口截图），标准化空间与 16:9 运行时空间不等比，roi 不可直接搬用集成。
- roi 格式 `x,y,w,h`（`--box` 收两点式 `x1,y1,x2,y2`）；产物默认写 `tools/ImageCropper/dst/`，stdout 打印绝对路径，建议 `-o` 指到本次工作目录。

## 定位与核对

- 已有可信的标准化坐标或能直接从图片程序化定位时，直接裁剪或量取 ROI，再回看产物，核对原点、宽高和目标边界；不用重复画网格。
- 只有目测难以确认的细边、低对比或相邻目标，才用 [网格定位参考](references/grid.md) 逐层缩小；已有可靠读数可以跳过粗层。使用网格时依据工具输出的 origin/cell 换算，别按缩放后的显示图猜格内比例。

**弧形/非矩形目标口径**：产物=外接矩形模板，图上弧外区域直接涂纯黑（像素 0），任务配 `"maskRange": [1, 255]` 排除涂黑像素——匹配时模板转灰度，纯黑（灰度 0）落在区间外不参与匹配（仓库实践即 ｢maskRange [1, 255] + 背景涂黑｣ ，见 `docs/zh-cn/protocol/task-schema.md` 的 maskRange 字段）。模板必须完整外接矩形、无缺角缺段；涂黑范围按第 0 步先验的目标形状划定（如圆形按外接矩形内圆外区域）。

**交付边界**：止于产出最终模板图与 roi/取色/maskRange 数值，整理产物绝对路径与数值回报用户；写入 `resource/template/` 与 `resource/tasks/*.json` 属任务集成步骤，由调用场景另行决定。

## ColorMatch 取色（color 子命令）

`color` 子命令对 roi 聚类主色，stdout 输出 JSON 草稿：`lower`/`upper` 为按聚类嵌套的三通道向量，`count` 为各簇阈值内的命中数（int；簇间可重叠、总和可超 roi 像素数，仅作主导色存在性参考，不可当精确计数或位置信息），`method` 为 cv::ColorConversionCodes 转换码，CLI 固定为 4（RGB），直接调 `colormatcher.py` 时可传 40（HSV）或 6（GRAY）。该草稿是工具自有格式，用于人工比对与选定阈值，不能直接并入任务 JSON——现任务里颜色相关的识别参数是 MatchTemplate 的 `method`（字符串 `RGBCount`/`HSVCount`）配 `colorScales` 二值化阈值，草稿的聚类主色用于帮选定 colorScales 的上下界。`--connected` 要求命中连成片（实心色块状态判断用），默认按像素计数。stdout 会先打 ｢Note: …｣ 标准化警告再输出 JSON，脚本化解析前需过滤。GUI 的 C/c 输出（仅首个聚类、向量单层展开）与 CLI 草稿结构不同，勿交叉对照。

## MaskRangeTool

`main.py` 是写死示例路径的演示脚本，agent 直接调 `mask_utils`（base_mask_ranges 预设见 `main.py` 顶部；`color` 支持 luv/hsv/rgb）：

```python
import sys
sys.path.insert(0, r"<仓库根>\tools\MaskRangeTool")
import cv2
from mask_utils import generate_mask_ranges, compare_2_image_with_mask_ranges
# 自动推荐 maskRanges；show=False 无头拿返回值，save 存直方图+mask 预览供回读
ranges = generate_mask_ranges(img, "luv", base_mask_ranges, show=False, save="preview.png")
# 两组图在给定 ranges 下的差异对比，验证 maskRange 区分度
compare_2_image_with_mask_ranges(img1, img2, ranges, "luv", show=False, save="cmp.png")
```
