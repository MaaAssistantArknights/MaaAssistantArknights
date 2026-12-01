#include "RoguelikeParameterAnalyzer.h"

#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Status.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/RegionOCRer.h"

/* bool asst::RoguelikeParameterAnalyzer::analyze()
{
    LogTraceFunction;
    return true;
}*/

int asst::RoguelikeParameterAnalyzer::update_chaos(const cv::Mat& image)
{
    return get_number(image, "Sami@Roguelike@SpecialValRecognition");
}

int asst::RoguelikeParameterAnalyzer::update_idea_count(const cv::Mat& image)
{
    return get_number(image, "Sarkaz@Roguelike@SpecialValRecognition");
}

int asst::RoguelikeParameterAnalyzer::get_number(const cv::Mat& image, const std::string& task_name)
{
    return read_number(image, task_name).value_or(0);
}

std::optional<int> asst::RoguelikeParameterAnalyzer::read_number(const cv::Mat& image, const std::string& task_name)
{
    int val = 0;
    OCRer analyzer(image);
    analyzer.set_task_info(task_name);
    analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
    analyzer.set_use_char_model(true);

    const auto result = analyzer.analyze();
    if (!result || result->empty() || !utils::chars_to_number(result->front().text, val)) {
        return std::nullopt;
    }
    return val;
}

std::optional<int> asst::RoguelikeParameterAnalyzer::read_live_points(const cv::Mat& image)
{
    if (image.empty()) {
        return std::nullopt;
    }

    const auto task = Task.get<OcrTaskInfo>("Roguelike@HpRecognition");
    cv::Mat hsv;
    cv::cvtColor(make_roi(image, task->roi), hsv, cv::COLOR_BGR2HSV);

    cv::Mat mask;
    cv::inRange(hsv, cv::Scalar(95, 120, 100), cv::Scalar(105, 255, 255), mask);
    cv::Mat digits;
    cv::cvtColor(mask, digits, cv::COLOR_GRAY2BGR);

    RegionOCRer analyzer(digits);
    analyzer.set_replace(task->replace_map);
    analyzer.set_use_char_model(true);
    const auto result = analyzer.analyze();
    int live_points = 0;
    if (!result || !utils::chars_to_number<int, true>(result->text, live_points)) {
        return std::nullopt;
    }
    return live_points;
}

int asst::RoguelikeParameterAnalyzer::update_hp(const cv::Mat& image)
{
    int hp_val;
    asst::OCRer analyzer(image);
    analyzer.set_task_info("Roguelike@HpRecognition");

    auto res_vec_opt = analyzer.analyze();
    if (!res_vec_opt) {
        return -1;
    }
    return utils::chars_to_number(res_vec_opt->front().text, hp_val) ? hp_val : 0;
}
