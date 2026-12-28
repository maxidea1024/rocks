#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Shared/LayeredSurfaceLayout.h>

namespace sandbox {

// 손으로 묶은 화소의 시험(LayeredVisualizeSelfTest, LayeredRadiaSurfaceSelfTest)의 장면 화소
// 격자다. 화소마다 사례가 하나다.
inline constexpr rocks::IntVec2 LayeredVisualizeGrid{8, 2};
inline constexpr rocks::uint32 LayeredVisualizeCaseCount = 16;

// 속성표에서 한 줄이 보여야 하는 값이다. text가 있으면 글자 그대로이고(없는 값은 "-"), 아니면 수
// count개다.
struct LayeredVisualizeRow {
    rocks::uint32 closure = 0;
    // LayeredVisualizeRow* 가운데 closure 줄이다.
    rocks::uint32 row = 0;
    const char* text = nullptr;
    rocks::uint32 count = 0;
    rocks::Vec3d values;
    // 표의 자릿수보다 더 봐주는 만큼이다.
    double slack = 0.0;
};

// 손으로 묶은 화소 하나와 그 화소가 보여야 하는 값이다.
struct LayeredVisualizeCase {
    static constexpr rocks::uint32 MaxWords = 26;
    static constexpr rocks::uint32 MaxRows = 24;

    // LayeredVisualizeKind*와 표에 찍히는 이름이다.
    rocks::uint32 kind = 0;
    const char* name = "Empty";
    rocks::uint32 closures = 0;
    rocks::uint32 bytes = 0;
    rocks::uint32 bases = 0;
    double occlusion = 0.0;
    double topRoughness = 0.0;
    rocks::Vec3d topNormal{0.0, 0.0, 1.0};
    // closure마다의 법선과 거칠기, 화면에 준 무게 × (확산색 + F0)(선형)다. 거칠기는 slab만 있다.
    rocks::Vec3d normals[rocks::render::LayeredMaxClosures];
    double roughness[rocks::render::LayeredMaxClosures] = {};
    rocks::Vec3d colors[rocks::render::LayeredMaxClosures];
    LayeredVisualizeRow rows[MaxRows];
    rocks::uint32 rowCount = 0;

    // 다층 저장의 단어와 최상층 데이터다.
    rocks::uint32 words[MaxWords] = {};
    rocks::uint32 wordCount = 0;
    rocks::uint32 topLayer = 0;
    // GBuffer 저장의 텍셀 넷이다(RGB10A2, RGBA8 셋).
    rocks::uint32 gbuffer[4] = {};
};

// 다층 저장의 사례다. 0–14는 배치 0–14이고 15는 closure 여덟 개짜리 복합이다.
LayeredVisualizeCase MakeLayeredVisualizeCase(rocks::uint32 index) noexcept;

// GBuffer 저장의 사례다. Unlit, DefaultLit, Hair, Cloth를 되풀이한다.
LayeredVisualizeCase MakeGBufferVisualizeCase(rocks::uint32 index) noexcept;

} // namespace sandbox
