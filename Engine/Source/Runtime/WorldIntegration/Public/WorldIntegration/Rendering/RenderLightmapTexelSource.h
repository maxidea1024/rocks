#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

namespace rocks {

// 편집기가 RenderSceneSubsystem::SetLightmapTexelMarks로 넘기는 atlas 하나의 texel
// 상태다(Docs/Design/Ignis 14.19.6절). Ignis의 ReadLightmapTexelMarks가 읽은 것을 그대로 가리킨다.
struct RenderLightmapTexelSource {
    // 게시한 계수 텍스처다(LightingAtlasTextures). 화면이 둘 가운데 하나를 쓰므로 둘 다 준다. 없는
    // 쪽은 null이다.
    AssetId hqCoefficients;
    AssetId lqCoefficients;
    // atlas의 크기다(HQ 텍스처의 높이는 이 두 배다).
    uint32 width = 0;
    uint32 height = 0;
    // texel마다 render::RenderLightmapTexelMark의 값이다. 행 우선이고 width × height개다.
    Span<const uint8> marks;
};

} // namespace rocks
