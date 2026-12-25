#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 RG의 추적하는 반사 확인이다(Docs/Design/Renderer 37.5o절 5–7). 반사 층(RGBA16Float, rgb는
// 빛 × 옅어짐, a는 옅어짐)을 CPU 경로 추적과 견준다. Deferred view에서만 쓴다.
namespace sandbox {

using RadiaReflectionCheckFn = void (*)(bool, const char*) noexcept;

// 어떤 표면을 견주는가다.
enum class RadiaReflectionSurfaces : rocks::uint8 {
    // 방의 모든 면(거칠기 0.45)이다.
    Rough,
    // 거울 바닥(M_SsrMirror)이다.
    MirrorFloor
};

void CheckRadiaReflection(const rocks::render::ViewDesc& view,
                          const rocks::Array<rocks::uint8>& layer,
                          const radia_test::RadiaSceneLight& light,
                          RadiaReflectionSurfaces surfaces, RadiaReflectionCheckFn check) noexcept;

// 카메라를 옮긴 바로 다음 프레임의 센 프레임 수(R16Float)다. 이어진 화소는 계속 센다.
void CheckRadiaReflectionFrames(const rocks::render::ViewDesc& view,
                                const rocks::Array<rocks::uint8>& frames,
                                RadiaReflectionCheckFn check) noexcept;

} // namespace sandbox
