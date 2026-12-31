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

inline constexpr rocks::uint8 PolyteFallbackInside = 1;
inline constexpr rocks::uint8 PolyteFallbackUnsure = 2;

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
    // Polyte page의 word와, GPU Scene 행마다의 셰이딩 bin이다.
    rocks::Span<const rocks::uint32> pages;
    rocks::Span<const rocks::uint32> bins;
    // GPU Scene 행이 조립 메시인가와, 그 메시의 붙임 표(Docs/Design/Polyte 11.4.1절)의 word다.
    // 조립 메시는 하나뿐이다.
    rocks::Span<const bool> assemblies;
    rocks::Span<const rocks::uint32> attachments;
    // Fallback만 쓴다. render 픽셀마다 보통 메시의 상자 안이면 PolyteFallbackInside, 경계에
    // 가까우면 PolyteFallbackUnsure이고, 안의 색이 fallbackColor다.
    rocks::Span<const rocks::uint8> fallback;
    rocks::Color fallbackColor;
    // 음영을 재는 매끈한 구의 GPU Scene 행과, 카메라에서 본 중심(앞, 오른쪽, 위)이다.
    // 구가 없으면 hasSphere가 거짓이다.
    bool hasSphere = true;
    rocks::uint32 sphereRow = 0;
    rocks::Vec3d sphereCenter;
};

// 칠한 색과 음영을 확인한다(Docs/Design/Polyte 6.5절). Overview는 ComparePolyteOverview가 본다.
// 실패는 log에 남긴다.
void ComparePolyteVisualization(PolyteTestLog& log, rocks::Allocator& allocator,
                                const PolyteVisualizeImage& image) noexcept;

// Overview의 칸마다 그 종류의 그림에서 온 픽셀인지 확인한다. images는 종류 1부터의 그림을 차례로
// 이은 것이고 Overview 앞까지 있어야 한다.
void ComparePolyteOverview(PolyteTestLog& log, rocks::Span<const rocks::uint8> images,
                           rocks::Span<const rocks::uint8> overview) noexcept;

} // namespace sandbox
#endif
