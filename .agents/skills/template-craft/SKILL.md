---
name: template-craft
description: 制作与调整 MAA 任务的识别资源：截模板图/抠模板、定位 roi/定坐标/量坐标、取色定 ColorMatch 类参数的阈值、调 maskRange/mask_ranges/掩码范围。用户提到截模板/裁模板/模板图、roi 坐标、取色、ColorMatch、给新活动或新界面做图像适配，或点名 ImageCropper/MaskRangeTool 时使用，即使用户没有明确说出工具名。
---

# 模板与识别资源制作（ImageCropper / MaskRangeTool）

- `tools/ImageCropper/`（截模板/定 roi/取色）：agent 用 CLI `cli.py`（无头）；GUI `main.py` 留给人拖框。
- `tools/MaskRangeTool/`（maskRange 灰度掩模、colorScales 数色范围调参，LUV/HSV/RGB）：直接 `import mask_utils` 调函数。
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

`main.py` 是写死示例路径的演示脚本，agent 直接调 `mask_utils`（base_mask_ranges 预设见 `main.py` 顶部；掩模颜色 `gray`/`luv`/`hsv`/`rgb`）：

任务里的 `maskRange` 是**灰度**掩模：MaaCore 先把模板转灰度再 `cv::inRange`，与 `colorScales` 的三通道不是一套东西。`calc_mask_from_ranges` 的 `color` 默认就是 `gray`，平时直接传灰度区间即可；收到二元组（或 `[1, 255]` 这种直接粘贴的写法）走灰度、三元组走 `colorScales`，三元组却没给 `rgb`/`hsv`/`luv` 会直接报错。

(0,0,0,0) 透明区域读进来是黑色（灰度 0），所以这类透明抠图模板取 `[[1, 255]]` 就足以排除背景；注意部分 PNG 的透明像素仍保留隐藏 RGB（实测草稿头像这类只 30%~50% 为纯黑），这种模板 maskRange 排不掉，别靠它抠图；再担心纯白背景参与匹配时用 `[[1, 254]]`。两者都先看预览，确有干扰再收窄。`main.py` 顶部有同名预设：

| 预设 | 区间 | 用途 |
| --- | --- | --- |
| `gray_base_mask_range_transparent` | `[[1, 255]]` | 模板带透明区域（抠图）时先试这个 |
| `gray_base_mask_range_default` | `[[1, 254]]` | 再去掉纯白，最常用 |
| `gray_base_mask_range_ignore_light` | `[[0, 200]]` | 亮色背景/白底干扰 |
| `gray_base_mask_range_ignore_dark` | `[[20, 255]]` | 暗色背景干扰 |
| `gray_base_mask_range_ignore_light_dark` | `[[20, 200]]` | 明暗背景都干扰 |

流程：先按模板来源选 `[[1, 255]]`（透明抠图）或 `[[1, 254]]`，看 4 面板预览，只在确有背景干扰时收窄；收窄后检查灰度直方图，若可用区域只剩一个窄峰（模板被削成近似平色），说明这个 maskRange 会毁掉 Ccoeff 的区分度——改用 `colorScales` + `RGBCount`/`HSVCount`，而不是继续收紧 `maskRange`。`generate_mask_ranges` 自动推荐在大部分平坦的模板上会给退化结果（如 `[44, 44]`），只当参考，不盲信结果里的单值区间。LUV 只用于分析：MaaCore 的 `colorScales` 只有 `RGBCount`/`HSVCount`，LUV 推荐值贴进任务会被按 RGB/HSV 解释。`compare_2_image_with_mask_ranges` 的 `mask_close` 也仅作用于本地预览的闭运算，任务的 `maskRange` 没有对应开关（JSON 的 `colorWithClose` 只作用于 `colorScales`）。

```python
import sys
sys.path.insert(0, r"<仓库根>\tools\MaskRangeTool")
import cv2
from mask_utils import calc_mask_from_ranges, generate_mask_ranges, compare_2_image_with_mask_ranges
# task maskRange：color 默认 gray，结果与 MaaCore 的 Hasher/Matcher 一致
mask = calc_mask_from_ranges(img, [[1, 254]])
# 自动推荐 maskRanges；show=False 无头拿返回值，save 存直方图+mask 预览供回读
# 灰度推荐直接返回 [lower, upper]，可原样粘进任务的 maskRange
ranges = generate_mask_ranges(img, "gray", [[1, 254]], show=False, save="preview.png")
# 两组图在给定 ranges 下的差异对比，验证 maskRange 区分度
compare_2_image_with_mask_ranges(img1, img2, ranges, show=False, save="cmp.png")
```
