#include "MaterialSceneTerrainVoxel.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/TerrainVoxelPatch.h>
#include <Renderer/TerrainVoxels.h>
#include <stdio.h>
#include <string.h>

// 장면 TX(지형 voxel) 대조다(Docs/Design/Renderer 45.2.12절 TNR1d3).
namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 TerrainVoxelLevels = 3;
constexpr usize TerrainVoxelBrickVoxels =
    static_cast<usize>(render::VoxelBrickSize) * render::VoxelBrickSize * render::VoxelBrickSize;
// 분리축 판정이 float 반올림으로 갈릴 수 있는 폭(voxel)이다.
constexpr double TerrainVoxelOverlapMargin = 1.0e-3;
// 지형 머티리얼(M_LitConstant) 기본색과 회색 대체, 허용(RGBA8 반올림 + 평균 반올림)이다.
constexpr double TerrainVoxelAlbedo[3] = {0.8, 0.5, 0.3};
constexpr double TerrainVoxelFallbackAlbedo = 0.5;
constexpr double TerrainVoxelAlbedoTolerance = 3.0 / 255.0;
// 채워진 voxel 가운데 기본색이어야 하는 비율과, 방향 있는 법선의 z 하한(지형의 가장 가파른 면은
// 약 0.68)이다. 불투명도는 삼각형이 닿기만 한 voxel도 채우고 재질은 voxel 가운데를 덮은 것만
// 그리므로, 정점이 voxel 경계에 놓인 이 지형은 계산으로 약 0.50이다. 장치의 raster 반올림에
// 뒤집히지 않게 그보다 낮게 둔다. 틀린 색은 따로 0개여야 한다.
constexpr double TerrainVoxelMatchedFraction = 0.4;
constexpr double TerrainVoxelNormalUp = 0.5;
// 그늘진 바닥 voxel의 밝기 상한(밝을 때의 비율)과 되돌아온 밝기의 허용이다.
constexpr double TerrainVoxelShadowedFraction = 0.25;
constexpr double TerrainVoxelRelitTolerance = 0.02;
// 그늘을 보는 바닥 범위(world x·y — 지형 가운데 아래)다.
constexpr double TerrainVoxelFloorMinX = 600.0;
constexpr double TerrainVoxelFloorMaxX = 1200.0;
constexpr double TerrainVoxelFloorHalfY = 300.0;
constexpr uint32 TerrainVoxelPrinted = 4;
// heightmap 텍스처의 한 변(texel), texel byte와 높이 복원(지형 2.2절)이다.
constexpr usize TerrainVoxelHeightTexelBytes = 4;
constexpr double TerrainVoxelHeightZero = 32768.0;
constexpr double TerrainVoxelHeightScale = 1.0 / 128.0;

int32 WrapPage(int32 value, int32 pages) noexcept {
    const int32 rest = value % pages;
    return rest < 0 ? rest + pages : rest;
}

// 창 안 페이지의 정적 brick이다(없으면 VoxelNoBrick).
uint32 TerrainVoxelBrickAt(const VoxelSceneViewReadback& voxel, int32 pages, uint32 level,
                           const IntVec3& page) noexcept {
    const usize slot = ((static_cast<usize>(level) * pages + WrapPage(page.z, pages)) * pages +
                        WrapPage(page.y, pages)) *
                           pages +
                       WrapPage(page.x, pages);
    return render::VoxelStaticBrickOf(voxel.pageTable[slot]);
}

usize TerrainVoxelTexel(const render::VoxelConeTracingSettings& settings, uint32 brick,
                        const IntVec3& cell) noexcept {
    const usize resolution = settings.brickPoolResolution;
    const IntVec3 origin = render::VoxelBrickOrigin(settings, brick);
    return ((static_cast<usize>(origin.z + cell.z) * resolution + (origin.y + cell.y)) *
                resolution +
            (origin.x + cell.x));
}

// readback 크기가 설정과 맞는가다(맞지 않으면 대조하지 않는다).
bool TerrainVoxelSized(const VoxelSceneViewReadback& voxel,
                       const render::VoxelConeTracingSettings& settings) noexcept {
    const usize resolution = settings.brickPoolResolution;
    const usize texels = resolution * resolution * resolution;
    const usize pages = settings.pagesPerAxis;
    return voxel.atlas.Size() == texels * 4 && voxel.albedo.Size() == texels * 4 &&
           voxel.normal.Size() == texels * 4 && voxel.radiance.Size() == texels * 8 &&
           voxel.pageTable.Size() == settings.levels * pages * pages * pages;
}

// 창 안 페이지를 단계·z·y·x 순으로 돈다. visit(level, page).
template <typename Visit>
void ForEachTerrainVoxelPage(const VoxelSceneViewReadback& voxel,
                             const render::VoxelConeTracingSettings& settings,
                             Visit&& visit) noexcept {
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    for (uint32 level = 0; level < settings.levels; ++level) {
        const IntVec3 origin = voxel.origins[level];
        for (int32 z = 0; z < pages; ++z) {
            for (int32 y = 0; y < pages; ++y) {
                for (int32 x = 0; x < pages; ++x) {
                    visit(level, IntVec3(origin.x + x, origin.y + y, origin.z + z));
                }
            }
        }
    }
}

// component 하나의 렌더 값과 heightmap mip 사슬이다(장치에 올린 것과 같은 byte).
struct TerrainVoxelComponent {
    explicit TerrainVoxelComponent(Allocator& allocator) noexcept : pixels(allocator) {
    }

    // mip texel의 local 높이다.
    double HeightAt(uint32 mip, int32 x, int32 y) const noexcept {
        const usize size = static_cast<usize>(desc.heightmapSize.x);
        usize first = 0;
        for (uint32 index = 0; index < mip; ++index) {
            first += (size >> index) * (size >> index);
        }

        const uint8* texel = pixels.Data() + (first + static_cast<usize>(y) * (size >> mip) +
                                              static_cast<usize>(x)) *
                                                 TerrainVoxelHeightTexelBytes;
        return (texel[2] * 256.0 + texel[1] - TerrainVoxelHeightZero) * TerrainVoxelHeightScale;
    }

    render::TerrainRenderDesc desc;
    Array<uint8> pixels;
};

Vec3d TerrainVoxelPosition(const render::VoxelLocalToVoxel& transform,
                           const Vec3d& local) noexcept {
    double out[3] = {};
    for (uint32 row = 0; row < 3; ++row) {
        const Vec4d& r = transform.rows[row];
        out[row] = r.x * local.x + r.y * local.y + r.z * local.z + r.w;
    }

    return Vec3d(out[0], out[1], out[2]);
}

// 조각의 칸마다 삼각형 둘을 out 뒤에 붙인다(VoxelizeTerrain.rsf와 같은 식).
bool AppendPatchTriangles(const TerrainVoxelComponent& component,
                          const render::TerrainVoxelPatch& patch, Array<Vec3d>& out) noexcept {
    const auto vertex = [&](int32 x, int32 y) noexcept {
        const float lodX = static_cast<float>(x) * patch.quadSize;
        const float lodY = static_cast<float>(y) * patch.quadSize;
        const double height = component.HeightAt(
            patch.mip,
            static_cast<int32>(math::Floor(lodX * patch.texelScale.x + patch.texelBias.x)),
            static_cast<int32>(math::Floor(lodY * patch.texelScale.y + patch.texelBias.y)));
        return TerrainVoxelPosition(
            patch.localToVoxel,
            Vec3d(patch.subsectionOrigin.x + lodX, patch.subsectionOrigin.y + lodY, height));
    };
    for (int32 y = 0; y < patch.quadCount.y; ++y) {
        for (int32 x = 0; x < patch.quadCount.x; ++x) {
            const int32 quadX = patch.firstQuad.x + x;
            const int32 quadY = patch.firstQuad.y + y;
            const Vec3d p00 = vertex(quadX, quadY);
            const Vec3d p10 = vertex(quadX + 1, quadY);
            const Vec3d p01 = vertex(quadX, quadY + 1);
            const Vec3d p11 = vertex(quadX + 1, quadY + 1);
            const Vec3d corners[] = {p00, p11, p10, p00, p01, p11};
            for (const Vec3d& corner : corners) {
                if (!out.TryPushBack(corner)) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 지형만 있는 장면의 opacity를 CPU 참조와 대조한다.
void CheckTerrainVoxelOpacity(const char* label, const VoxelSceneViewReadback& voxel,
                              const render::VoxelConeTracingSettings& settings,
                              TerrainVoxelSceneCheck check) noexcept {
    SystemAllocator allocator;
    Array<TerrainVoxelComponent> components(allocator);
    bool ok = true;
    for (uint32 index = 0; ok && index < TerrainSceneComponentGrid * TerrainSceneComponentGrid;
         ++index) {
        const uint32 cx = index % TerrainSceneComponentGrid;
        const uint32 cy = index / TerrainSceneComponentGrid;
        ok = components.TryPushBack(TerrainVoxelComponent(allocator)).IsOk() &&
             FillTerrainSceneSharedHeightmap(components[index].pixels);
        if (ok) {
            components[index].desc = TerrainSceneSharedDesc(cx, cy, render::RenderHandle{}, {}, {});
        }
    }

    Array<render::TerrainVoxelPatch> patches(allocator);
    Array<Vec3d> triangles(allocator);
    Array<uint8> opacity(allocator);
    Array<uint8> ambiguous(allocator);
    ok = ok && opacity.TryResize(TerrainVoxelBrickVoxels) &&
         ambiguous.TryResize(TerrainVoxelBrickVoxels);
    uint32 solid[TerrainVoxelLevels] = {};
    uint32 mismatches = 0;
    uint32 missing = 0;
    uint32 skipped = 0;
    ForEachTerrainVoxelPage(voxel, settings, [&](uint32 level, const IntVec3& page) noexcept {
        if (!ok) {
            return;
        }

        // 단계 k의 voxel은 칸의 2^k배라 LOD k다.
        triangles.Clear();
        for (const TerrainVoxelComponent& component : components) {
            patches.Clear();
            ok = ok && render::AppendTerrainVoxelPatches(component.desc, level, settings, level,
                                                         page, IntVec3(0, 0, 0), patches)
                           .IsOk();
            for (const render::TerrainVoxelPatch& patch : patches) {
                ok = ok && AppendPatchTriangles(component, patch, triangles);
            }
        }

        ok = ok && render::ComputeVoxelizeReference(triangles.View(), TerrainVoxelOverlapMargin,
                                                    opacity.View(), ambiguous.View());
        if (!ok) {
            return;
        }

        const uint32 brick =
            TerrainVoxelBrickAt(voxel, static_cast<int32>(settings.pagesPerAxis), level, page);
        for (usize index = 0; index < TerrainVoxelBrickVoxels; ++index) {
            solid[level] += opacity[index];
            if (ambiguous[index] != 0) {
                ++skipped;
                continue;
            }

            if (brick == render::VoxelNoBrick) {
                missing += opacity[index];
                continue;
            }

            const int32 at = static_cast<int32>(index);
            const int32 side = static_cast<int32>(render::VoxelBrickSize);
            const IntVec3 cell(at % side, (at / side) % side, at / (side * side));
            const bool filled = voxel.atlas[TerrainVoxelTexel(settings, brick, cell) * 4] != 0;
            if (filled != (opacity[index] != 0)) {
                if (mismatches < TerrainVoxelPrinted) {
                    printf("    %s scene TX opacity level %u page (%d, %d, %d) cell (%d, %d, %d): "
                           "gpu %d expected %d\n",
                           label, level, page.x, page.y, page.z, cell.x, cell.y, cell.z,
                           filled ? 1 : 0, opacity[index] != 0 ? 1 : 0);
                }

                ++mismatches;
            }
        }
    });
    check(ok, "scene TX computes its CPU voxel reference");
    printf("    %s scene TX opacity: solid %u/%u/%u, mismatches %u, solid without a brick %u, "
           "ambiguous %u\n",
           label, solid[0], solid[1], solid[2], mismatches, missing, skipped);
    check(ok && mismatches == 0 && missing == 0,
          "scene TX terrain voxels match the CPU reference in every clipmap level");
    check(solid[0] > 0 && solid[1] > 0 && solid[2] > 0,
          "scene TX has terrain voxels in every clipmap level");
}

bool TerrainVoxelNear(const uint8* albedo, const double (&expected)[3]) noexcept {
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        same = same && math::Abs(albedo[channel] / 255.0 - expected[channel]) <=
                           TerrainVoxelAlbedoTolerance;
    }

    return same;
}

// 채워진 voxel의 albedo와 법선이다(메시가 없는 장면 — 모두 지형이다).
void CheckTerrainVoxelMaterial(const char* label, const VoxelSceneViewReadback& voxel,
                               const render::VoxelConeTracingSettings& settings,
                               TerrainVoxelSceneCheck check) noexcept {
    constexpr double fallbackColor[3] = {TerrainVoxelFallbackAlbedo, TerrainVoxelFallbackAlbedo,
                                         TerrainVoxelFallbackAlbedo};
    uint32 opaque = 0;
    uint32 matched = 0;
    uint32 fallback = 0;
    uint32 wrong = 0;
    uint32 directed = 0;
    uint32 upward = 0;
    ForEachTerrainVoxelPage(voxel, settings, [&](uint32 level, const IntVec3& page) noexcept {
        const uint32 brick =
            TerrainVoxelBrickAt(voxel, static_cast<int32>(settings.pagesPerAxis), level, page);
        if (brick == render::VoxelNoBrick) {
            return;
        }

        const int32 side = static_cast<int32>(render::VoxelBrickSize);
        for (int32 index = 0; index < side * side * side; ++index) {
            const IntVec3 cell(index % side, (index / side) % side, index / (side * side));
            const usize texel = TerrainVoxelTexel(settings, brick, cell);
            if (voxel.atlas[texel * 4] == 0) {
                continue;
            }

            ++opaque;
            const uint8* albedo = voxel.albedo.Data() + texel * 4;
            if (TerrainVoxelNear(albedo, TerrainVoxelAlbedo)) {
                ++matched;
            } else if (TerrainVoxelNear(albedo, fallbackColor)) {
                ++fallback;
            } else {
                if (wrong < TerrainVoxelPrinted) {
                    printf("    %s scene TX albedo level %u page (%d, %d, %d) cell (%d, %d, %d): "
                           "(%u, %u, %u)\n",
                           label, level, page.x, page.y, page.z, cell.x, cell.y, cell.z, albedo[0],
                           albedo[1], albedo[2]);
                }

                ++wrong;
            }

            const uint8* normal = voxel.normal.Data() + texel * 4;
            if (normal[3] != 0) {
                ++directed;
                upward += normal[2] / 255.0 * 2.0 - 1.0 >= TerrainVoxelNormalUp ? 1u : 0u;
            }
        }
    });
    printf("    %s scene TX material: opaque %u, albedo matched %u, gray %u, wrong %u, directed "
           "normals %u (upward %u)\n",
           label, opaque, matched, fallback, wrong, directed, upward);
    check(wrong == 0 && matched > 0 && matched >= opaque * TerrainVoxelMatchedFraction,
          "scene TX terrain voxels hold the terrain material color without any mesh");
    check(directed > 0 && upward == directed, "scene TX terrain voxel normals face up");
}

// FloorShadow 프레임 하나의 요약이다: 지형 높이 범위(바닥 위) voxel 수와 단계 0 바닥 voxel의
// 밝기(red)다.
struct TerrainVoxelFloorFrame {
    uint32 terrainVoxels = 0;
    uint32 floorVoxels = 0;
    double darkest = 0.0;
    double brightest = 0.0;
};

TerrainVoxelFloorFrame
MeasureTerrainVoxelFloor(const VoxelSceneViewReadback& voxel,
                         const render::VoxelConeTracingSettings& settings) noexcept {
    TerrainVoxelFloorFrame out;
    const double voxelSize = render::VoxelSizeOfLevel(settings, 0);
    const double pageSize = render::VoxelPageSizeOfLevel(settings, 0);
    ForEachTerrainVoxelPage(voxel, settings, [&](uint32 level, const IntVec3& page) noexcept {
        const uint32 brick =
            TerrainVoxelBrickAt(voxel, static_cast<int32>(settings.pagesPerAxis), level, page);
        if (level != 0 || brick == render::VoxelNoBrick) {
            return;
        }

        const int32 side = static_cast<int32>(render::VoxelBrickSize);
        for (int32 index = 0; index < side * side * side; ++index) {
            const IntVec3 cell(index % side, (index / side) % side, index / (side * side));
            const usize texel = TerrainVoxelTexel(settings, brick, cell);
            if (voxel.atlas[texel * 4] == 0) {
                continue;
            }

            const Vec3d center(page.x * pageSize + (cell.x + 0.5) * voxelSize,
                               page.y * pageSize + (cell.y + 0.5) * voxelSize,
                               page.z * pageSize + (cell.z + 0.5) * voxelSize);
            if (center.z > TerrainVoxelSceneFloor.z + voxelSize) {
                ++out.terrainVoxels;
                continue;
            }

            if (center.x < TerrainVoxelFloorMinX || center.x > TerrainVoxelFloorMaxX ||
                math::Abs(center.y) > TerrainVoxelFloorHalfY) {
                continue;
            }

            uint16 red = 0;
            memcpy(&red, voxel.radiance.Data() + texel * 8, sizeof(red));
            const double value = Float16{red}.ToFloat();
            out.darkest = out.floorVoxels == 0 ? value : math::Min(out.darkest, value);
            out.brightest = out.floorVoxels == 0 ? value : math::Max(out.brightest, value);
            ++out.floorVoxels;
        }
    });
    return out;
}

void CheckTerrainVoxelFloor(const char* label, const TerrainVoxelSceneReadback& run,
                            const render::VoxelConeTracingSettings& settings,
                            TerrainVoxelSceneCheck check) noexcept {
    TerrainVoxelFloorFrame frames[TerrainVoxelSceneFloorFrames];
    for (uint32 frame = 0; frame < TerrainVoxelSceneFloorFrames; ++frame) {
        if (!TerrainVoxelSized(run.frames[frame], settings)) {
            check(false, "scene TX floor run voxel resources read back");
            return;
        }

        frames[frame] = MeasureTerrainVoxelFloor(run.frames[frame], settings);
        printf("    %s scene TX floor frame %u: terrain voxels %u, floor voxels %u, radiance %.4f "
               "to %.4f\n",
               label, frame, frames[frame].terrainVoxels, frames[frame].floorVoxels,
               frames[frame].darkest, frames[frame].brightest);
    }

    const TerrainVoxelFloorFrame& pending = frames[0];
    const TerrainVoxelFloorFrame& bound = frames[TerrainVoxelSceneBindFrame];
    const TerrainVoxelFloorFrame& unshadowed = frames[TerrainVoxelSceneShadowOffFrame];
    check(pending.floorVoxels > 0 && bound.floorVoxels == pending.floorVoxels &&
              unshadowed.floorVoxels == pending.floorVoxels,
          "scene TX floor voxels stay in every frame");
    check(pending.terrainVoxels == 0 && pending.darkest > 0.0,
          "scene TX pending heightmaps make no terrain voxels and no voxel shadow");
    check(bound.terrainVoxels > 0,
          "scene TX terrain voxels appear when the heightmaps become ready");
    check(bound.brightest <= pending.darkest * TerrainVoxelShadowedFraction,
          "scene TX terrain shadows the floor voxels when its heightmaps become ready");
    check(unshadowed.terrainVoxels == bound.terrainVoxels,
          "scene TX terrain keeps its voxels when it stops casting shadows");
    check(math::Abs(unshadowed.darkest - pending.darkest) <=
                  pending.darkest * TerrainVoxelRelitTolerance &&
              math::Abs(unshadowed.brightest - pending.brightest) <=
                  pending.brightest * TerrainVoxelRelitTolerance,
          "scene TX floor voxels are lit again when the terrain stops casting shadows");
}

} // namespace

render::VoxelConeTracingSettings TerrainVoxelSceneSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = TerrainVoxelLevels;
    settings.pagesPerAxis = 8;
    settings.minVoxelSize = static_cast<float>(TerrainSceneQuadSize);
    settings.brickPoolResolution = 128;
    // 모든 페이지를 한 프레임에 갱신한다.
    settings.brickUpdatesPerFrame = 512;
    settings.integrationMode = 1;
    settings.bounces = 1;
    settings.temporalFilter = false;
    settings.translucencyVolume = false;
    settings.relightBudget = 0;
    settings.sunShadowMap = true;
    return settings;
}

void CheckTerrainVoxelScene(const char* label, const TerrainVoxelSceneReadback& terrainOnly,
                            const TerrainVoxelSceneReadback& floorShadow,
                            TerrainVoxelSceneCheck check) noexcept {
    const render::VoxelConeTracingSettings settings = TerrainVoxelSceneSettings();
    const bool present = terrainOnly.present && terrainOnly.frames.Size() == 1 &&
                         TerrainVoxelSized(terrainOnly.frames[0], settings);
    check(present, "scene TX terrain run draws and reads its voxel resources");
    if (present) {
        CheckTerrainVoxelOpacity(label, terrainOnly.frames[0], settings, check);
        CheckTerrainVoxelMaterial(label, terrainOnly.frames[0], settings, check);
    }

    const bool floorPresent =
        floorShadow.present && floorShadow.frames.Size() == TerrainVoxelSceneFloorFrames;
    check(floorPresent, "scene TX floor run draws every frame");
    if (floorPresent) {
        CheckTerrainVoxelFloor(label, floorShadow, settings, check);
    }
}

} // namespace sandbox
