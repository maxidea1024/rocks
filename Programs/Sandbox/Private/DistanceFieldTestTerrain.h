#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/DeviceTypes.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/GlobalDistanceFieldTerrain.h>

namespace sandbox {

// 전역 거리장 self-test의 지형이다(Docs/Design/Renderer 37.5s절 7). 나란한 component 둘이
// heightmap 하나를 나눠 쓴다. 높이는 물결이고, 구멍 weightmap은 component의 가운데를 뚫는다.
//
// 사용 예:
//   FieldTerrain terrain(allocator);
//   ok = terrain.Build();
//   auto heightmap = bench.AddTexture(FieldTerrain::TextureDesc(), terrain.heights.View());
//   add.desc = FieldTerrain::Component(0, placement, heightmap);
//   comparer.SetTerrains(terrain.Images(), thickness);
struct FieldTerrain {
    static constexpr rocks::uint32 SubsectionQuads = 7;
    static constexpr rocks::uint32 Subsections = 2;
    static constexpr rocks::uint32 ComponentQuads = SubsectionQuads * Subsections;
    static constexpr rocks::uint32 ComponentTexels = (SubsectionQuads + 1) * Subsections;
    static constexpr rocks::uint32 Components = 2;
    // 칸 한 변(cm)과, 표면이 드는 local 높이의 반이다.
    static constexpr double QuadSize = 20.0;
    static constexpr double HalfHeight = 3.0;

    explicit FieldTerrain(rocks::Allocator& allocator) noexcept
        : heights(allocator), holes(allocator) {
    }

    // 두 텍스처의 픽셀을 만든다.
    bool Build() noexcept;

    // 두 텍스처의 기술이다(BGRA8, mip 하나).
    static rocks::graphics::TextureDesc TextureDesc() noexcept;

    // component 하나다. placement는 칸 단위의 배율을 뺀 자리(회전과 이동)이고, 지형 원점의 것이다.
    static rocks::render::TerrainRenderDesc
    Component(rocks::uint32 index, const rocks::Mat4d& placement,
              rocks::render::RenderTextureRef heightmap) noexcept;

    // 구멍을 뚫는다.
    static void AddHoles(rocks::render::TerrainRenderDesc& desc,
                         rocks::render::RenderTextureRef weightmap) noexcept;

    rocks::render::GlobalFieldTerrainImages Images() const noexcept;

    rocks::Array<rocks::uint8> heights;
    rocks::Array<rocks::uint8> holes;
};

} // namespace sandbox
