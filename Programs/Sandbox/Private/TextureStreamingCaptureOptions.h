#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace sandbox {

// 텍스처 스트리밍을 움직인 뒤 찍는 실행(TextureStreamingCapture)이 찍기 전에 할 일과 보고
// 파일이다(Docs/Design/TextureStreaming 5.9.2·5.10.7절). lowerMips, sweeps, pin 가운데 많아야
// 하나만 준다.
struct TextureStreamingCaptureOptions {
    // 0이 아니면 render.texture_streaming.mip_bias를 그만큼 올려 mip을 내렸다가 되돌린다.
    rocks::uint32 lowerMips = 0;
    // 카메라가 왕복하는 동안 메모리를 잰다. 카메라는 호스트가 움직인다
    // (screen::ScreenCameraPath::Sweep).
    bool sweeps = false;
    // null이 아니면 이 텍스처의 모든 mip에 pin을 걸고, 풀을 줄여 철회시킨 뒤 되돌린다.
    rocks::AssetId pin;
    // null이면 보고를 쓰지 않는다. 글은 이 값을 받은 객체보다 오래 살아야 한다.
    const char* reportPath = nullptr;
};

} // namespace sandbox
