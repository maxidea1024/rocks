#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/ViewDesc.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestRenderer.h"

namespace sandbox {

// 시각화가 칠하기 전 화면의 색이고, 칠한 화면은 render 크기의 이 배수다.
inline constexpr rocks::LinearColor PolyteVisualizeSource{0.8f, 0.4f, 0.6f, 1.0f};
inline constexpr rocks::int32 PolyteVisualizeScale = 2;

// 칠한 그림 하나와 그것을 만든 visibility buffer다.
struct PolyteVisualizeImage {
    rocks::render::PolyteVisualization mode = rocks::render::PolyteVisualization::None;
    // RGBA8, PolyteTestScreen × PolyteVisualizeScale이다.
    rocks::Span<const rocks::uint8> painted;
    rocks::Span<const rocks::uint64> visibility;
    // 보이는 목록의 word다.
    rocks::Span<const rocks::uint32> visible;
    // 이 깊이보다 먼 픽셀은 다른 물체 뒤다. 없으면 0이다.
    float wall = 0.0f;
    // 음영을 재는 매끈한 구의 GPU Scene 행과, 카메라에서 본 중심(앞, 오른쪽, 위)이다.
    rocks::uint32 sphereRow = 0;
    rocks::Vec3d sphereCenter;
};

// 칠한 색과 음영을 확인한다(Docs/Design/Polyte 6.5절). 실패는 log에 남긴다.
void ComparePolyteVisualization(PolyteTestLog& log, rocks::Allocator& allocator,
                                const PolyteVisualizeImage& image) noexcept;

} // namespace sandbox
#endif
