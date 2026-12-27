#pragma once

#include "RendererTestMaterials.h"

#include <Core/Math/Matrix4.h>
#include <RenderData/RenderTerrainDesc.h>

// 전역 거리장의 지형 시험이 함께 쓰는 component다(Docs/Design/Renderer 37.5s절 7).
namespace terrain_field_test {

using namespace rocks;

// subsection 한 변의 칸 수와 subsection 수, heightmap 한 변의 texel 수다.
inline constexpr uint32 SubsectionQuads = 7;
inline constexpr uint32 Subsections = 2;
inline constexpr uint32 ComponentQuads = SubsectionQuads * Subsections;
inline constexpr uint32 SubsectionTexels = SubsectionQuads + 1;
inline constexpr uint32 HeightmapSide = SubsectionTexels * Subsections;
inline constexpr int32 LastLod = 2;
// 칸 한 변(cm)과 component 한 변(cm)이다.
inline constexpr double QuadSize = 100.0;
inline constexpr double ComponentSize = ComponentQuads * QuadSize;
inline constexpr double HeightExtent = 500.0;

inline const render::RenderMaterialId Materials[1] = {renderer_test::DrawMaterialId};
inline const uint8 LodMaterials[LastLod + 1] = {0, 0, 0};

inline render::RenderTerrainId TerrainId(uint32 index) noexcept {
    return render::RenderTerrainId{SlotHandle{index, 1}};
}

// 격자 칸 (gridX, 0)에 놓인 component다.
inline render::TerrainRenderDesc DescAt(int32 gridX, render::RenderTextureRef heightmap) noexcept {
    render::TerrainRenderDesc desc;
    const double x = gridX * ComponentSize;
    desc.componentSizeQuads = ComponentQuads;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    Mat4d transform = Mat4d::Translation(Vec3d(x, 0.0, 0.0));
    transform.m[0] = QuadSize;
    transform.m[5] = QuadSize;
    transform.m[10] = QuadSize;
    desc.localToWorld = transform;
    const double halfQuads = ComponentQuads / 2.0;
    desc.localBounds.center = Vec3d(halfQuads, halfQuads, 0.0);
    desc.localBounds.extent = Vec3d(halfQuads, halfQuads, HeightExtent / QuadSize);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    desc.bounds.origin = Vec3d(x + ComponentSize / 2.0, ComponentSize / 2.0, 0.0);
    desc.bounds.boxExtent = Vec3d(ComponentSize / 2.0, ComponentSize / 2.0, HeightExtent);
    desc.bounds.sphereRadius = desc.bounds.boxExtent.Length();
    desc.heightmap = heightmap;
    desc.heightmapSize =
        IntVec2(static_cast<int32>(HeightmapSide), static_cast<int32>(HeightmapSide));
    const float texel = 1.0f / static_cast<float>(HeightmapSide);
    desc.heightmapScaleBias = Vec4(texel, texel, 0.0f, 0.0f);
    desc.gridCoord = IntVec2(gridX, 0);
    desc.sectionBase = IntVec2(gridX * static_cast<int32>(ComponentQuads), 0);
    desc.materials = Materials;
    desc.lodToMaterial = LodMaterials;
    desc.lastLodIndex = LastLod;
    return desc;
}

} // namespace terrain_field_test
