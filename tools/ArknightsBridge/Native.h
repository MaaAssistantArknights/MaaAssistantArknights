#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct GameInput GameInput;
    GameInput* gameInputCreate(uint32_t windowID);
    void gameInputDestroy(GameInput* input);
    bool gameTouchDown(GameInput* input, int32_t horizontal, int32_t vertical);
    bool gameTouchMove(GameInput* input, int32_t horizontal, int32_t vertical);
    bool gameTouchUp(GameInput* input);
    bool ownsConnection(int32_t pid, uint16_t clientPort, uint16_t serverPort);
    bool convertPixels(const uint8_t* rgba, uint8_t* bgr, int32_t width, int32_t height);
    const char* controllerVersion(void);

#ifdef __cplusplus
}
#endif
