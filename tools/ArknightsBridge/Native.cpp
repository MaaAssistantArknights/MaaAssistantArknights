#include "Native.h"
#include <MaaControlUnit/MacOSControlUnitAPI.h>
#include <algorithm>
#include <libproc.h>
#include <memory>
#include <netinet/in.h>
#include <opencv2/imgproc.hpp>
#include <sys/socket.h>
#include <vector>

struct GameInput
{
    MaaMacOSControlUnitHandle unit;

    explicit GameInput(uint32_t windowID) :
        unit(MaaMacOSControlUnitCreate(windowID, MaaMacOSScreencapMethod_None, MaaMacOSInputMethod_Gesture))
    {
    }

    GameInput(const GameInput&) = delete;
    GameInput& operator=(const GameInput&) = delete;

    ~GameInput()
    {
        if (unit) {
            MaaMacOSControlUnitDestroy(unit);
        }
    }
};

const char* controllerVersion()
{
    return MaaMacOSControlUnitGetVersion();
}

GameInput* gameInputCreate(uint32_t windowID)
{
    if (windowID == 0) {
        return nullptr;
    }
    try {
        auto input = std::make_unique<GameInput>(windowID);
        if (!input->unit || !input->unit->connect()) {
            return nullptr;
        }
        return input.release();
    }
    catch (...) {
        return nullptr;
    }
}

void gameInputDestroy(GameInput* input)
{
    delete input;
}

bool gameTouchDown(GameInput* input, int32_t horizontal, int32_t vertical)
{
    try {
        return input->unit->touch_down(0, horizontal, vertical, 1);
    }
    catch (...) {
        return false;
    }
}

bool gameTouchMove(GameInput* input, int32_t horizontal, int32_t vertical)
{
    try {
        return input->unit->touch_move(0, horizontal, vertical, 1);
    }
    catch (...) {
        return false;
    }
}

bool gameTouchUp(GameInput* input)
{
    try {
        return input->unit->touch_up(0);
    }
    catch (...) {
        return false;
    }
}

bool convertPixels(const uint8_t* rgba, uint8_t* bgr, int32_t width, int32_t height)
{
    try {
        cv::Mat source(height, width, CV_8UC4, const_cast<uint8_t*>(rgba));
        cv::Mat destination(height, width, CV_8UC3, bgr);
        cv::cvtColor(source, destination, cv::COLOR_RGBA2BGR);
        return true;
    }
    catch (...) {
        return false;
    }
}

bool ownsConnection(int32_t pid, uint16_t clientPort, uint16_t serverPort)
try {
    int bytes = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
    if (bytes <= 0) {
        return false;
    }
    std::vector<proc_fdinfo> entries(bytes / sizeof(proc_fdinfo) + 32);
    bytes = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, entries.data(), int(entries.size() * sizeof(proc_fdinfo)));
    if (bytes <= 0) {
        return false;
    }
    const auto count = std::min(entries.size(), bytes / sizeof(proc_fdinfo));
    for (size_t index = 0; index < count; ++index) {
        const auto& entry = entries[index];
        if (entry.proc_fdtype != PROX_FDTYPE_SOCKET) {
            continue;
        }
        socket_fdinfo socketInfo {};
        if (proc_pidfdinfo(pid, entry.proc_fd, PROC_PIDFDSOCKETINFO, &socketInfo, sizeof(socketInfo)) !=
            sizeof(socketInfo)) {
            continue;
        }
        if (socketInfo.psi.soi_kind != SOCKINFO_TCP || socketInfo.psi.soi_family != AF_INET) {
            continue;
        }
        const auto& connection = socketInfo.psi.soi_proto.pri_tcp.tcpsi_ini;
        if (ntohs(connection.insi_lport) == clientPort && ntohs(connection.insi_fport) == serverPort &&
            ntohl(connection.insi_laddr.ina_46.i46a_addr4.s_addr) == INADDR_LOOPBACK &&
            ntohl(connection.insi_faddr.ina_46.i46a_addr4.s_addr) == INADDR_LOOPBACK) {
            return true;
        }
    }
    return false;
}
catch (...) {
    return false;
}
