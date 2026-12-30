#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 잡음 제거기다(UE GPU Lightmass Denoiser — Docs/Design/Ignis 10.3절). Oidn은 Intel Open Image
// Denoise, FireflyRemover는 튀는 표본만 거르는 간단한 필터다.
ROCKS_ENUM()
enum class LightBakeDenoiser : uint8 {
    Oidn,
    FireflyRemover
};

} // namespace rocks
