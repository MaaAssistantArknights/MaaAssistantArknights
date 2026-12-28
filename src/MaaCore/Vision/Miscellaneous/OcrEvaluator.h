#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <meojson/json.hpp>

#include "Common/AsstMsg.h"
#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/OcrPack.h"
#include "MaaUtils/NoWarningCV.hpp"

namespace asst
{
struct OcrEvalCase
{
    std::string id;
    std::string image_path;
    Rect roi;
    bool use_char_model = false;
    bool without_det = false;
};

struct OcrEvalOutcome
{
    bool ok = false;
    std::string error;
    OcrPack::ResultsVec results;
    OcrRuntimeStatus runtime_status;
    int64_t elapsed_ms = 0;
};

class OcrEvaluator
{
public:
    static std::optional<cv::Mat> load_eval_image(const std::string& utf8_path);
    static OcrEvalOutcome eval_case(const OcrEvalCase& eval_case, OcrPack* ocr_pack = nullptr);
    static json::object runtime_status_to_json(const OcrRuntimeStatus& status);
    static bool
        run_batch_json(const std::string& request_json, const std::function<void(AsstMsg, const json::value&)>& emit);
};
} // namespace asst
