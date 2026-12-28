#include "MaterialSceneTerrainContent.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/TerrainHeightBlocks.h>
#include <string.h>

// 지형 시험 장면의 절차 지형이다(Docs/Design/Renderer 45.2.10절, Docs/Design/Terrain 3.10.4절).
namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 TerrainSceneHeightmapTexels =
    (TerrainSceneSubsectionQuads + 1) * TerrainSceneSubsections;
constexpr uint32 TerrainSceneHeightmapMips = 5;
// 높이 식(local 단위): 언덕 진폭·x·y 파수(칸마다 rad)와 x 방향 기울기다.
constexpr double TerrainSceneHillHeight = 3.0;
constexpr double TerrainSceneWaveX = 0.35;
constexpr double TerrainSceneWaveY = 0.3;
constexpr double TerrainSceneSlope = 0.08;
// 평평한 지형의 local 상자가 높이의 위아래로 갖는 여유다.
constexpr double TerrainSceneFlatExtent = 0.5;
// heightmap 16 bit 높이의 0 높이 값과 local 단위당 값이다(UE DecodePackedHeight — TERRAIN_ZSCALE
// 1/128).
constexpr double TerrainSceneHeightZero = 32768.0;
constexpr double TerrainSceneHeightPerUnit = 128.0;
constexpr double TerrainSceneHeightMax = 65535.0;
// 법선 byte 부호화(n × 127.5 + 127.5)다.
constexpr double TerrainSceneNormalHalfRange = 127.5;
constexpr uint32 TerrainSceneHeightmapTexelBytes = 4;
// 16 bit 높이를 나누는 아래 byte 마스크와 위 byte 자리다.
constexpr uint32 TerrainSceneHeightLowMask = 0xFFu;
constexpr uint32 TerrainSceneHeightHighShift = 8;

// 지형 격자 좌표(칸 — 지형 원점부터)의 local 높이다.
double TerrainSceneHeight(double x, double y) noexcept {
    return TerrainSceneHillHeight * math::Sin(x * TerrainSceneWaveX) *
               math::Cos(y * TerrainSceneWaveY) +
           TerrainSceneSlope * x;
}

// local 법선이다(높이 식의 기울기 — 칸과 높이 단위가 같은 배율이다).
Vec3d TerrainSceneNormal(double x, double y) noexcept {
    const double dx = TerrainSceneHillHeight * TerrainSceneWaveX *
                          math::Cos(x * TerrainSceneWaveX) * math::Cos(y * TerrainSceneWaveY) +
                      TerrainSceneSlope;
    const double dy = -TerrainSceneHillHeight * TerrainSceneWaveY *
                      math::Sin(x * TerrainSceneWaveX) * math::Sin(y * TerrainSceneWaveY);
    return Vec3d(-dx, -dy, 1.0).TryNormalize().Value();
}

// 산마루의 local 높이와 법선이다(y는 읽지 않는다).
double TerrainSceneRidge(double x, double) noexcept {
    const double half = static_cast<double>(TerrainSceneSubsectionQuads);
    return TerrainSceneRidgeHeight * (1.0 - math::Abs(x - half) / half);
}

Vec3d TerrainSceneRidgeNormal(double x, double) noexcept {
    const double half = static_cast<double>(TerrainSceneSubsectionQuads);
    const double slope = TerrainSceneRidgeHeight / half;
    const double dx = x < half ? slope : x > half ? -slope : 0.0;
    return Vec3d(-dx, 0.0, 1.0).TryNormalize().Value();
}

// 평평한 지형의 local 높이와 법선이다(자리는 읽지 않는다).
double TerrainSceneFlat(double, double) noexcept {
    return TerrainSceneFlatHeight;
}

Vec3d TerrainSceneFlatNormal(double, double) noexcept {
    return Vec3d(0.0, 0.0, 1.0);
}

uint16 PackTerrainSceneHeight(double height) noexcept {
    return static_cast<uint16>(
        math::Clamp(math::Round(height * TerrainSceneHeightPerUnit + TerrainSceneHeightZero), 0.0,
                    TerrainSceneHeightMax));
}

uint8 TerrainSceneByte(double value) noexcept {
    const double clamped = math::Clamp(math::Round(value), 0.0, 255.0);
    return static_cast<uint8>(clamped);
}

// mip 한 축의 texel 번호를 component 안 칸 좌표로 바꾼다. subsectionVerts는 그 mip의 subsection
// 정점 수(8 >> mip)다: LOD 정점 간격은 7 / (정점 수 − 1)칸이다(UE LOD 정점 배치). 정점이 하나뿐인
// mip(그리지 않는 LOD)은 subsection 시작이다.
double TerrainSceneMipCoord(uint32 texel, uint32 subsectionVerts) noexcept {
    if (subsectionVerts <= 1) {
        return subsectionVerts == 1 ? static_cast<double>(texel * TerrainSceneSubsectionQuads)
                                    : 0.0;
    }

    const uint32 subsection = texel / subsectionVerts;
    const uint32 vertex = texel % subsectionVerts;
    return static_cast<double>(subsection * TerrainSceneSubsectionQuads) +
           static_cast<double>(vertex) * static_cast<double>(TerrainSceneSubsectionQuads) /
               static_cast<double>(subsectionVerts - 1);
}

// 높이·법선 식 하나로 component (cx, cy)의 heightmap mip 사슬을 채운다.
bool FillHeightmapOf(double (*heightAt)(double, double) noexcept,
                     Vec3d (*normalAt)(double, double) noexcept, uint32 cx, uint32 cy,
                     Array<uint8>& out) noexcept {
    const graphics::TextureDesc desc = TerrainSceneHeightmapDesc();
    if (!out.TryResize(graphics::TextureDataBytes(desc))) {
        return false;
    }

    usize at = 0;
    for (uint32 mip = 0; mip < TerrainSceneHeightmapMips; ++mip) {
        const uint32 size = TerrainSceneHeightmapTexels >> mip;
        const uint32 subsectionVerts = size / TerrainSceneSubsections;
        for (uint32 ty = 0; ty < size; ++ty) {
            for (uint32 tx = 0; tx < size; ++tx) {
                const double x = static_cast<double>(cx * TerrainSceneComponentQuads) +
                                 TerrainSceneMipCoord(tx, subsectionVerts);
                const double y = static_cast<double>(cy * TerrainSceneComponentQuads) +
                                 TerrainSceneMipCoord(ty, subsectionVerts);
                const uint32 height = PackTerrainSceneHeight(heightAt(x, y));
                const Vec3d normal = normalAt(x, y);
                out[at + 0] = TerrainSceneByte(normal.x * TerrainSceneNormalHalfRange +
                                               TerrainSceneNormalHalfRange);
                out[at + 1] = static_cast<uint8>(height & TerrainSceneHeightLowMask);
                out[at + 2] = static_cast<uint8>(height >> TerrainSceneHeightHighShift);
                out[at + 3] = TerrainSceneByte(normal.y * TerrainSceneNormalHalfRange +
                                               TerrainSceneNormalHalfRange);
                at += TerrainSceneHeightmapTexelBytes;
            }
        }
    }

    return at == out.Size();
}

} // namespace

uint16 TerrainScenePackedHeight(double x, double y) noexcept {
    return PackTerrainSceneHeight(TerrainSceneHeight(x, y));
}

graphics::TextureDesc TerrainSceneHeightmapDesc() noexcept {
    graphics::TextureDesc desc;
    desc.width = TerrainSceneHeightmapTexels;
    desc.height = TerrainSceneHeightmapTexels;
    desc.mipLevels = TerrainSceneHeightmapMips;
    desc.format = graphics::PixelFormat::BGRA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    desc.sampler.addressU = graphics::AddressMode::Clamp;
    desc.sampler.addressV = graphics::AddressMode::Clamp;
    desc.sampler.addressW = graphics::AddressMode::Clamp;
    return desc;
}

bool FillTerrainSceneHeightmap(uint32 cx, uint32 cy, Array<uint8>& out) noexcept {
    return FillHeightmapOf(&TerrainSceneHeight, &TerrainSceneNormal, cx, cy, out);
}

bool FillTerrainSceneRidgeHeightmap(Array<uint8>& out) noexcept {
    return FillHeightmapOf(&TerrainSceneRidge, &TerrainSceneRidgeNormal, 0, 0, out);
}

bool FillTerrainSceneFlatHeightmap(Array<uint8>& out) noexcept {
    return FillHeightmapOf(&TerrainSceneFlat, &TerrainSceneFlatNormal, 0, 0, out);
}

render::TerrainRenderDesc TerrainSceneDesc(uint32 cx, uint32 cy, render::RenderHandle heightmap,
                                           Span<const render::RenderMaterialId> materials,
                                           Span<const uint8> lodToMaterial) noexcept {
    const double half = static_cast<double>(TerrainSceneComponentQuads) * 0.5;
    const double centerX = static_cast<double>(cx * TerrainSceneComponentQuads) + half;
    const Vec3d corner =
        TerrainSceneOrigin + Vec3d(static_cast<double>(cx * TerrainSceneComponentQuads),
                                   static_cast<double>(cy * TerrainSceneComponentQuads), 0.0) *
                                 TerrainSceneQuadSize;
    const double heightExtent = TerrainSceneHillHeight + TerrainSceneSlope * half;
    render::TerrainRenderDesc desc;
    desc.gridCoord = IntVec2(static_cast<int32>(cx), static_cast<int32>(cy));
    desc.sectionBase = IntVec2(static_cast<int32>(cx * TerrainSceneComponentQuads),
                               static_cast<int32>(cy * TerrainSceneComponentQuads));
    desc.componentSizeQuads = TerrainSceneComponentQuads;
    desc.subsectionSizeQuads = TerrainSceneSubsectionQuads;
    desc.numSubsections = TerrainSceneSubsections;
    desc.localToWorld =
        Mat4d::Scale(Vec3d(TerrainSceneQuadSize, TerrainSceneQuadSize, TerrainSceneQuadSize)) *
        Mat4d::Translation(corner);
    desc.actorWorldPosition = TerrainSceneOrigin;
    desc.localBounds.center = Vec3d(half, half, TerrainSceneSlope * centerX);
    desc.localBounds.extent = Vec3d(half, half, heightExtent);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    desc.bounds.origin = corner + desc.localBounds.center * TerrainSceneQuadSize;
    desc.bounds.boxExtent = desc.localBounds.extent * TerrainSceneQuadSize;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * TerrainSceneQuadSize;
    desc.heightmap = render::RenderTextureRef{heightmap.slot};
    const float texel = 1.0f / static_cast<float>(TerrainSceneHeightmapTexels);
    desc.heightmapScaleBias = Vec4(texel, texel, 0.0f, 0.0f);
    desc.heightmapSize = IntVec2(static_cast<int32>(TerrainSceneHeightmapTexels),
                                 static_cast<int32>(TerrainSceneHeightmapTexels));
    desc.materials = materials;
    desc.lodToMaterial = lodToMaterial;
    desc.lastLodIndex = TerrainSceneLastLod;
    return desc;
}

render::TerrainRenderDesc TerrainSceneFlatDesc(render::RenderHandle heightmap,
                                               Span<const render::RenderMaterialId> materials,
                                               Span<const uint8> lodToMaterial) noexcept {
    render::TerrainRenderDesc desc = TerrainSceneDesc(0, 0, heightmap, materials, lodToMaterial);
    desc.localBounds.center.z = TerrainSceneFlatHeight;
    desc.localBounds.extent.z = TerrainSceneFlatExtent;
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    return desc;
}

void PlaceTerrainSceneFlat(const Vec3d& center, double quad,
                           render::TerrainRenderDesc& desc) noexcept {
    const Vec3d origin = center - desc.localBounds.center * quad;
    desc.localToWorld = Mat4d::Scale(Vec3d(quad, quad, quad)) * Mat4d::Translation(origin);
    desc.actorWorldPosition = origin;
    desc.bounds.origin = center;
    desc.bounds.boxExtent = desc.localBounds.extent * quad;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * quad;
}

void PlaceTerrainSceneUpright(const Vec3d& center, double quad,
                              render::TerrainRenderDesc& desc) noexcept {
    // 행렬식이 양수라 윗면이 카메라를 본다.
    Mat4d placed = Mat4d::Identity();
    placed.At(0, 0) = 0.0;
    placed.At(0, 2) = quad;
    placed.At(1, 1) = quad;
    placed.At(2, 0) = -quad;
    placed.At(2, 2) = 0.0;
    const Vec3d local = desc.localBounds.center;
    const Vec3d origin = center - Vec3d(-local.z * quad, local.y * quad, local.x * quad);
    placed.At(3, 0) = origin.x;
    placed.At(3, 1) = origin.y;
    placed.At(3, 2) = origin.z;
    desc.localToWorld = placed;
    desc.actorWorldPosition = origin;
    const Vec3d extent = desc.localBounds.extent;
    desc.bounds.origin = center;
    desc.bounds.boxExtent = Vec3d(extent.z, extent.y, extent.x) * quad;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * quad;
}

graphics::TextureDesc TerrainSceneSharedHeightmapDesc() noexcept {
    graphics::TextureDesc desc = TerrainSceneHeightmapDesc();
    desc.width = TerrainSceneHeightmapTexels * TerrainSceneComponentGrid;
    desc.height = TerrainSceneHeightmapTexels * TerrainSceneComponentGrid;
    return desc;
}

bool FillTerrainSceneSharedHeightmap(Array<uint8>& out) noexcept {
    if (!out.TryResize(graphics::TextureDataBytes(TerrainSceneSharedHeightmapDesc()))) {
        return false;
    }

    SystemAllocator allocator;
    Array<uint8> own(allocator);
    for (uint32 cy = 0; cy < TerrainSceneComponentGrid; ++cy) {
        for (uint32 cx = 0; cx < TerrainSceneComponentGrid; ++cx) {
            if (!FillTerrainSceneHeightmap(cx, cy, own)) {
                return false;
            }

            usize ownMip = 0;
            usize sharedMip = 0;
            for (uint32 mip = 0; mip < TerrainSceneHeightmapMips; ++mip) {
                const usize size = TerrainSceneHeightmapTexels >> mip;
                const usize sharedSize = size * TerrainSceneComponentGrid;
                const usize rowBytes = size * TerrainSceneHeightmapTexelBytes;
                for (usize y = 0; y < size; ++y) {
                    const usize target = sharedMip + ((cy * size + y) * sharedSize + cx * size) *
                                                         TerrainSceneHeightmapTexelBytes;
                    memcpy(out.Data() + target, own.Data() + ownMip + y * rowBytes, rowBytes);
                }

                ownMip += size * rowBytes;
                sharedMip += sharedSize * sharedSize * TerrainSceneHeightmapTexelBytes;
            }
        }
    }

    return true;
}

render::TerrainRenderDesc TerrainSceneSharedDesc(uint32 cx, uint32 cy,
                                                 render::RenderHandle heightmap,
                                                 Span<const render::RenderMaterialId> materials,
                                                 Span<const uint8> lodToMaterial) noexcept {
    render::TerrainRenderDesc desc = TerrainSceneDesc(cx, cy, heightmap, materials, lodToMaterial);
    const uint32 size = TerrainSceneHeightmapTexels * TerrainSceneComponentGrid;
    const float texel = 1.0f / static_cast<float>(size);
    const float share = 1.0f / static_cast<float>(TerrainSceneComponentGrid);
    desc.heightmapScaleBias =
        Vec4(texel, texel, static_cast<float>(cx) * share, static_cast<float>(cy) * share);
    desc.heightmapSize = IntVec2(static_cast<int32>(size), static_cast<int32>(size));
    return desc;
}

bool FillTerrainSceneHeightBlocks(uint32 cx, uint32 cy, Array<Vec2>& out) noexcept {
    const uint32 side = render::TerrainHeightBlocksPerSide(TerrainSceneComponentQuads);
    if (!out.TryResize(render::TerrainHeightBlockCount(TerrainSceneComponentQuads))) {
        return false;
    }

    constexpr float unset = static_cast<float>(TerrainSceneHeightMax);
    for (Vec2& range : out) {
        range = Vec2(unset, -unset);
    }

    for (uint32 mip = 0; mip <= static_cast<uint32>(TerrainSceneLastLod); ++mip) {
        const uint32 size = TerrainSceneHeightmapTexels >> mip;
        const uint32 subsectionVerts = size / TerrainSceneSubsections;
        for (uint32 ty = 0; ty < size; ++ty) {
            for (uint32 tx = 0; tx < size; ++tx) {
                const double x = TerrainSceneMipCoord(tx, subsectionVerts);
                const double y = TerrainSceneMipCoord(ty, subsectionVerts);
                const double packed = TerrainScenePackedHeight(
                    static_cast<double>(cx * TerrainSceneComponentQuads) + x,
                    static_cast<double>(cy * TerrainSceneComponentQuads) + y);
                const float height = static_cast<float>((packed - TerrainSceneHeightZero) /
                                                        TerrainSceneHeightPerUnit);
                // 묶음 가장자리의 정점은 양쪽 묶음이 센다.
                for (uint32 blockY = 0; blockY < side; ++blockY) {
                    for (uint32 blockX = 0; blockX < side; ++blockX) {
                        constexpr double quads = render::TerrainHeightBlockQuads;
                        if (x < blockX * quads || x > (blockX + 1) * quads || y < blockY * quads ||
                            y > (blockY + 1) * quads) {
                            continue;
                        }

                        Vec2& range = out[static_cast<usize>(blockY) * side + blockX];
                        range.x = math::Min(range.x, height);
                        range.y = math::Max(range.y, height);
                    }
                }
            }
        }
    }

    return true;
}

} // namespace sandbox
