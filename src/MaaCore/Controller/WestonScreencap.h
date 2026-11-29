#pragma once

#include <filesystem>
#include <memory>

namespace cv
{
class Mat;
}

namespace asst
{
class WestonScreencap
{
public:
    explicit WestonScreencap(const std::filesystem::path& socket_path);
    ~WestonScreencap();

    bool screencap(cv::Mat& image, int width, int height);

private:
    struct Connection;
    std::unique_ptr<Connection> m_connection;
};
}
