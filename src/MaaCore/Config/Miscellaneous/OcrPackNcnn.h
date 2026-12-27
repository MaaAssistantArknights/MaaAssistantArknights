#pragma once

#ifdef __ANDROID__

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Common/AsstTypes.h"
#include "MaaUtils/NoWarningCV.hpp" // DetBox 用到 cv::Point2f，需完整 cv 类型

namespace ncnn
{
class Allocator;
class Net;
}

namespace asst
{

class OcrPackNcnn
{
public:
    using Result = TextRect;
    using ResultsVec = std::vector<Result>;

    OcrPackNcnn();
    ~OcrPackNcnn();

    // det/rec 的 .ncnn.param/.bin + rec 的 keys.txt
    bool load(
        const std::filesystem::path& det_param,
        const std::filesystem::path& det_bin,
        const std::filesystem::path& rec_param,
        const std::filesystem::path& rec_bin,
        const std::filesystem::path& keys_path);

    bool initialized() const { return m_loaded; }

    void set_cpu_threads(int num) { m_cpu_threads = num > 0 ? num : 1; }

    static int default_cpu_threads();

    // without_det 时把整张 image 当作一行文本只跑 rec；否则 det -> 裁切 -> rec。
    // 推理失败时返回 std::nullopt；返回的 rect 为 4 点框的轴对齐外接矩形（与 fastdeploy 版语义一致）。
    std::optional<ResultsVec> recognize(const cv::Mat& image, bool without_det);

private:
    // DBNet 检测出的一个候选框（已还原到原图坐标系，与 fastdeploy 同样取整）
    struct DetBox
    {
        cv::Point pts[4]; // 左上、右上、右下、左下
        float score = 0.f;
    };

    struct SharedDet; // det Net 及其内存池，同路径的实例间共享

    bool setup_net(ncnn::Net& net, const std::filesystem::path& param, const std::filesystem::path& bin) const;
    std::shared_ptr<SharedDet>
        acquire_shared_det(const std::filesystem::path& param, const std::filesystem::path& bin) const;

    std::optional<std::vector<DetBox>> detect(const cv::Mat& image) const;
    // 透视摆正裁出文本行（竖排自动旋正）
    static cv::Mat crop_rotated(const cv::Mat& image, const DetBox& box);
    // 单行文本识别：成功时写入 utf-8 文本和平均置信度，空文本也可能是有效结果；
    // max_wh_ratio 为同批最大宽高比，决定补边后的画布宽度
    bool recognize_line(
        const cv::Mat& line,
        float max_wh_ratio,
        Result& result,
        ncnn::Allocator* blob_alloc = nullptr,
        ncnn::Allocator* workspace_alloc = nullptr) const;

    std::shared_ptr<SharedDet> m_det;
    std::unique_ptr<ncnn::Net> m_rec;
    std::vector<std::string> m_charset; // [<blank>] + keys (+ space)，按 rec 输出维度对齐
    int m_cpu_threads = 2;
    bool m_loaded = false;
    bool m_rec_output_is_prob = false;
    bool m_rec_dynamic_width = false; // rec 模型能否接受 320 以外的输入宽度（加载时探测）
};
}

#endif // __ANDROID__
