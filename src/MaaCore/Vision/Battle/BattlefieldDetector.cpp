#include "BattlefieldDetector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

#include "MaaUtils/NoWarningCV.hpp"

#include "Config/Miscellaneous/TilePack.h"
#include "Config/OnnxSessions.h"
#include "Config/TaskData.h"
#include "Utils/Logger.hpp"

using namespace asst;

BattlefieldDetector::ResultOpt BattlefieldDetector::analyze() const
{
    LogTraceFunction;

    Result result { .object_of_interest = m_object_of_interest };
    bool analyzed = false;

    if (m_object_of_interest.operators) {
        result.operators = operator_analyze();
        analyzed = true;
    }

    if (!analyzed) {
        return std::nullopt;
    }

    return result;
}

std::vector<BattlefieldDetector::OperatorResult> BattlefieldDetector::operator_analyze() const
{
    const double x_scale = 640.0 / m_image.cols;
    const double y_scale = 640.0 / m_image.rows;

    cv::Mat image;
    cv::resize(m_image, image, cv::Size(), x_scale, y_scale, cv::INTER_AREA);
    std::vector<float> input = image_to_tensor(image);

    constexpr int64_t batch_size = 1;
    std::array<int64_t, 4> input_shape { batch_size, image.channels(), image.cols, image.rows };

    auto lease = OnnxSessions::get_instance().acquire_lease("operators_det");
    OnnxSessions::InferOutput infer_output;
    if (!lease.infer(input, input_shape, infer_output) || infer_output.shape.size() < 3) {
        LogError << __FUNCTION__ << "| operators_det inference failed";
        return {};
    }

    const float* raw_output = infer_output.data.data();
    // output_shape is { 1, 5, 8400 }
    const std::vector<int64_t>& output_shape = infer_output.shape;

    // yolov8 的 onnx 输出和前面的 v5, v7 等似乎不太一样，目前网上 yolov8 的 demo 较少，文档也没找到
    // 这里的输出解析是我跟着数据推测的：
    // center_x0, center_x1, ..... center_x8399
    // center_y0, center_y1, ..... center_y8399
    // w0, w1, ..... w8399
    // h0, h1, ..... h8399
    // conf0, conf1, ..... conf8399
    // 如果后面要做多分类，可能得再看下怎么改（我也不知道shape会变成啥样）
    std::vector<std::vector<float>> output(output_shape[1]);
    for (int64_t i = 0; i < output_shape[1]; i++) {
        output[i] = std::vector<float>(raw_output + i * output_shape[2], raw_output + (i + 1) * output_shape[2]);
    }

#ifdef ASST_DEBUG

    const int draw_offset_y = static_cast<int>(m_image.rows * -0.15);
    const int draw_offset_h = static_cast<int>(m_image.rows * 0.13);

#endif

    std::vector<OperatorResult> all_results;
    const auto& conf_vec = output.back();
    for (size_t i = 0; i < conf_vec.size(); ++i) {
        float score = conf_vec[i];
        constexpr float Threshold = 0.3f;
        if (score < Threshold) {
            continue;
        }

        int center_x = static_cast<int>(output[0][i] / x_scale);
        int center_y = static_cast<int>(output[1][i] / y_scale);
        int w = static_cast<int>(output[2][i] / x_scale);
        int h = static_cast<int>(output[3][i] / y_scale);

        int x = center_x - w / 2;
        int y = center_y - h / 2;
        Rect rect { x, y, w, h };

        all_results.emplace_back(OperatorResult { OperatorResult::Cls::Operator, rect, score });
    }

    auto nms_results = NMS(std::move(all_results));

#ifdef ASST_DEBUG

    for (const auto& box : nms_results) {
        Rect draw_rect = box.rect;
        draw_rect.y += draw_offset_y;
        draw_rect.height += draw_offset_h;
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(draw_rect), cv::Scalar(0, 0, 255), 5);
        cv::putText(
            m_image_draw,
            std::to_string(box.score),
            cv::Point(draw_rect.x, draw_rect.y - 10),
            cv::FONT_HERSHEY_PLAIN,
            1.2,
            cv::Scalar(0, 0, 255),
            2);
    }
#endif

    return nms_results;
}
