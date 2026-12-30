#include "DistanceFieldTestTerrain.h"

#include "SelfTestMaterial.h"
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 FieldTerrainWidth = FieldTerrain::ComponentTexels * FieldTerrain::Components;
constexpr uint32 FieldTerrainHeight = FieldTerrain::ComponentTexels;
constexpr int32 FieldTerrainLastLod = 2;
constexpr uint32 FieldTerrainHoleChannel = 1;
constexpr uint8 FieldTerrainLodMaterials[FieldTerrainLastLod + 1] = {0, 0, 0};

// 지형 원점에서 센 칸 좌표다.
double FieldTerrainQuad(uint32 texel) noexcept {
    constexpr uint32 Texels = FieldTerrain::SubsectionQuads + 1;
    return static_cast<double>(texel / Texels * FieldTerrain::SubsectionQuads + texel % Texels);
}

double FieldTerrainHeightAt(double x, double y) noexcept {
    return 1.6 * math::Sin(0.45 * x) + 1.1 * math::Cos(0.5 * y + 0.2 * x);
}

} // namespace

bool FieldTerrain::Build() noexcept {
    const usize bytes = usize{FieldTerrainWidth} * FieldTerrainHeight * 4;
    if (!heights.TryResize(bytes) || !holes.TryResize(bytes)) {
        return false;
    }

    for (uint32 y = 0; y < FieldTerrainHeight; ++y) {
        for (uint32 x = 0; x < FieldTerrainWidth; ++x) {
            const usize at = (usize{y} * FieldTerrainWidth + x) * 4;
            const double height = FieldTerrainHeightAt(FieldTerrainQuad(x), FieldTerrainQuad(y));
            const uint32 packed = static_cast<uint32>(math::Round(height * 128.0 + 32768.0));
            // 법선은 옆 texel의 기울기를 쓰므로 위를 보는 값만 적는다.
            heights[at] = 128;
            heights[at + 1] = static_cast<uint8>(packed & 0xFFu);
            heights[at + 2] = static_cast<uint8>(packed >> 8u);
            heights[at + 3] = 128;

            // 다른 channel은 모두 차 있다. 고른 channel(G)만 가운데가 뚫린다.
            const uint32 column = x % ComponentTexels;
            const bool hole = column >= 5 && column <= 10 && y >= 5 && y <= 10;
            holes[at] = 255;
            holes[at + 1] = hole ? uint8{255} : uint8{0};
            holes[at + 2] = 255;
            holes[at + 3] = 255;
        }
    }

    return true;
}

graphics::TextureDesc FieldTerrain::TextureDesc() noexcept {
    graphics::TextureDesc desc;
    desc.width = FieldTerrainWidth;
    desc.height = FieldTerrainHeight;
    desc.format = graphics::PixelFormat::BGRA8Unorm;
    desc.sampler.addressU = graphics::AddressMode::Clamp;
    desc.sampler.addressV = graphics::AddressMode::Clamp;
    return desc;
}

render::TerrainRenderDesc FieldTerrain::Component(uint32 index, const Mat4d& placement,
                                                  render::RenderTextureRef heightmap) noexcept {
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = ComponentQuads;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    desc.gridCoord = IntVec2(static_cast<int32>(index), 0);
    desc.sectionBase = IntVec2(static_cast<int32>(index * ComponentQuads), 0);
    desc.localToWorld =
        Mat4d::Translation(Vec3d(static_cast<double>(index * ComponentQuads), 0.0, 0.0)) *
        Mat4d::Scale(Vec3d(QuadSize, QuadSize, QuadSize)) * placement;
    const double half = ComponentQuads / 2.0;
    desc.localBounds.center = Vec3d(half, half, 0.0);
    desc.localBounds.extent = Vec3d(half, half, HalfHeight);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();

    // 회전한 상자를 감싼다.
    Vec3d extent;
    for (int axis = 0; axis < 3; ++axis) {
        const Vec3d along = desc.localToWorld.GetScaledAxis(axis);
        const double size = desc.localBounds.extent[axis];
        extent = extent + Vec3d(math::Abs(along.x), math::Abs(along.y), math::Abs(along.z)) * size;
    }

    desc.bounds.origin = desc.localToWorld.TransformPoint(desc.localBounds.center);
    desc.bounds.boxExtent = extent;
    desc.bounds.sphereRadius = extent.Length();
    desc.actorWorldPosition = placement.GetTranslation();
    desc.heightmap = heightmap;
    desc.heightmapSize =
        IntVec2(static_cast<int32>(FieldTerrainWidth), static_cast<int32>(FieldTerrainHeight));
    desc.heightmapScaleBias =
        Vec4(1.0f / FieldTerrainWidth, 1.0f / FieldTerrainHeight,
             static_cast<float>(index * ComponentTexels) / FieldTerrainWidth, 0.0f);
    desc.materials = SelfTestSectionMaterials;
    desc.lodToMaterial = FieldTerrainLodMaterials;
    desc.lastLodIndex = FieldTerrainLastLod;
    return desc;
}

void FieldTerrain::AddHoles(render::TerrainRenderDesc& desc,
                            render::RenderTextureRef weightmap) noexcept {
    // weightmap은 heightmap과 같은 배치이고 texel의 가운데를 읽는다.
    constexpr float TexelX = 1.0f / FieldTerrainWidth;
    constexpr float TexelY = 1.0f / FieldTerrainHeight;
    desc.holeWeightmap = weightmap;
    desc.holeChannel = FieldTerrainHoleChannel;
    desc.weightmapScaleBias = Vec4(TexelX, TexelY, desc.heightmapScaleBias.z + 0.5f * TexelX,
                                   desc.heightmapScaleBias.w + 0.5f * TexelY);
    desc.weightmapSubsectionOffset =
        Vec2((SubsectionQuads + 1) * TexelX, (SubsectionQuads + 1) * TexelY);
}

render::GlobalFieldTerrainImages FieldTerrain::Images() const noexcept {
    render::GlobalFieldTerrainImages images;
    images.heightmap = heights.View();
    images.heightmapWidth = FieldTerrainWidth;
    images.holes = holes.View();
    images.holesWidth = FieldTerrainWidth;
    images.holesHeight = FieldTerrainHeight;
    return images;
}

} // namespace sandbox
