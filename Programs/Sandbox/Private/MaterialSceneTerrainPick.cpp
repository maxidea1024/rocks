#include "MaterialSceneTerrainPick.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

#include <stdio.h>
#include <string.h>

// 장면 TP(지형 picking과 선택 외곽선 — Docs/Design/Renderer 45.2.13절 TNR1e) 배치와 대조다.
namespace sandbox {

using namespace rocks;

namespace {

// 지형 가운데의 world x, 칸 하나와 높이 1 단위의 크기(cm)다. 카메라에서 400 cm라 칸 하나가 8
// 픽셀이다.
constexpr double TerrainPickX = 500.0;
constexpr double TerrainPickQuad = 25.0;
constexpr double TerrainPickHeightScale = 6.0;
constexpr double TerrainPickHalfQuads =
    static_cast<double>(TerrainSceneComponentQuads * TerrainSceneComponentGrid) * 0.5;
// 벽 가운데의 x와 반 크기(cm)다.
constexpr double TerrainPickWallX = 900.0;
constexpr double TerrainPickWallHalfDepth = 10.0;
constexpr double TerrainPickWallHalfWidth = 1000.0;
// view 깊이가 이보다 멀면 벽이다(지형과 벽 사이).
constexpr double TerrainPickWallViewDepth = 650.0;
// 24 bit unorm 깊이의 값 마스크이자 최댓값이다.
constexpr uint32 TerrainPickDepth24Mask = 0x00FF'FFFFu;

constexpr usize TerrainPickPixelBytes = 4;
// 장면 깊이 허용(상대·절대 cm)이다.
constexpr double TerrainPickDepthRelative = 0.01;
constexpr double TerrainPickDepthAbsolute = 1.0;
// 외곽선 색 허용(sRGB byte)과 외곽선이 윤곽에서 닿을 수 있는 거리(픽셀 — 정찰 ±2, 대각 1, 윤곽
// 1)다.
constexpr int32 TerrainPickColorTolerance = 2;
constexpr int32 TerrainPickOutlineReach = 4;
// 헛통과를 막는 하한이다: 비교한 지도 칸, 그 가운데 구멍 칸, 경계·윤곽 픽셀.
constexpr uint32 TerrainPickMinCells = 200;
constexpr uint32 TerrainPickMinHoleCells = 4;
constexpr uint32 TerrainPickMinEdgePixels = 50;
constexpr uint32 TerrainPickPrinted = 4;
// 선택한 component마다 다른 generation의 시작 값이다.
constexpr uint32 TerrainPickFirstGeneration = 3;

// 픽셀 (x, y)에 보이는 것이다. 화면 밖은 벽이다.
uint8 VisibleAt(const TerrainPickSceneReadback& run, int32 x, int32 y) noexcept {
    return x < 0 || y < 0 || x >= run.size.x || y >= run.size.y
               ? TerrainPickSceneWall
               : run.visible[static_cast<usize>(y) * run.size.x + x];
}

// 반지름 reach 안이 모두 가운데와 같은가다. coverage면 지형인지 벽인지만 견준다.
bool IsUniform(const TerrainPickSceneReadback& run, int32 x, int32 y, int32 reach,
               bool coverage) noexcept {
    const auto valueAt = [&](int32 px, int32 py) noexcept {
        const uint8 value = VisibleAt(run, px, py);
        return coverage ? static_cast<uint8>(value == TerrainPickSceneWall ? 1 : 0) : value;
    };
    const uint8 center = valueAt(x, y);
    for (int32 dy = -reach; dy <= reach; ++dy) {
        for (int32 dx = -reach; dx <= reach; ++dx) {
            if (valueAt(x + dx, y + dy) != center) {
                return false;
            }
        }
    }

    return true;
}

const uint8* PixelOf(const TerrainPickSceneReadback& run, uint32 step, int32 x, int32 y) noexcept {
    return run.displays[step].Data() +
           (static_cast<usize>(y) * run.size.x + x) * TerrainPickPixelBytes;
}

// 3×3 이웃에 color가 있는가다.
bool HasColorNear(const TerrainPickSceneReadback& run, uint32 step, int32 x, int32 y,
                  const Color& color) noexcept {
    const uint8 expected[3] = {color.r, color.g, color.b};
    for (int32 dy = -1; dy <= 1; ++dy) {
        for (int32 dx = -1; dx <= 1; ++dx) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= run.size.x || y + dy >= run.size.y) {
                continue;
            }

            const uint8* value = PixelOf(run, step, x + dx, y + dy);
            bool same = true;
            for (uint32 channel = 0; channel < 3; ++channel) {
                same = same && math::Abs(static_cast<int32>(value[channel]) - expected[channel]) <=
                                   TerrainPickColorTolerance;
            }

            if (same) {
                return true;
            }
        }
    }

    return false;
}

// 화면에 보이는 것이 visible일 때 결과 칸의 기대다.
bool CellMatches(const render::EditorPickResult& result, usize cell, uint8 visible) noexcept {
    const bool wall = visible == TerrainPickSceneWall;
    const render::RenderInstanceId instance =
        wall ? render::RenderInstanceId{SlotHandle{0, 1}} : render::RenderInstanceId{};
    const render::RenderTerrainId terrain =
        wall ? render::RenderTerrainId{} : TerrainPickSceneId(visible);
    return result.instances[cell] == instance && result.terrains[cell] == terrain &&
           (result.elements.IsEmpty() || result.elements[cell] == 0);
}

void CheckTerrainPickPoints(const TerrainPickSceneReadback& run,
                            TerrainPickSceneCheck check) noexcept {
    uint32 compared = 0;
    uint32 holes = 0;
    uint32 mismatches = 0;
    bool centers = true;
    bool depths = true;
    for (uint32 probe = 0; probe < TerrainPickScenePointCount; ++probe) {
        const render::EditorPickResult& result = run.picks.results[probe];
        const IntVec2 point = run.points[probe];
        const usize cells = static_cast<usize>(result.size.x) * result.size.y;
        if (result.status != render::EditorPickStatus::Ok ||
            result.kind != render::EditorPickKind::Point || result.instances.Size() != cells ||
            result.terrains.Size() != cells || cells == 0) {
            ++mismatches;
            centers = false;
            printf("    scene TP probe %u: status %u, map %d x %d with %llu instances, %llu "
                   "terrains\n",
                   probe, static_cast<uint32>(result.status), result.size.x, result.size.y,
                   static_cast<unsigned long long>(result.instances.Size()),
                   static_cast<unsigned long long>(result.terrains.Size()));
            continue;
        }

        for (int32 cy = 0; cy < result.size.y; ++cy) {
            for (int32 cx = 0; cx < result.size.x; ++cx) {
                const int32 x = result.origin.x + cx;
                const int32 y = result.origin.y + cy;
                if (!IsUniform(run, x, y, 1, false)) {
                    continue;
                }

                const usize cell = static_cast<usize>(cy) * result.size.x + cx;
                const uint8 visible = VisibleAt(run, x, y);
                ++compared;
                holes += visible == TerrainPickSceneWall ? 1u : 0u;
                if (CellMatches(result, cell, visible)) {
                    continue;
                }

                if (mismatches++ < TerrainPickPrinted) {
                    printf("    scene TP probe %u pixel (%d, %d): instance %u:%u, terrain %u:%u, "
                           "the screen shows %u\n",
                           probe, x, y, result.instances[cell].slot.index,
                           result.instances[cell].slot.generation, result.terrains[cell].slot.index,
                           result.terrains[cell].slot.generation, visible);
                }
            }
        }

        const int32 cx = point.x - result.origin.x;
        const int32 cy = point.y - result.origin.y;
        const bool inside = cx >= 0 && cy >= 0 && cx < result.size.x && cy < result.size.y;
        centers = centers && inside &&
                  CellMatches(result, static_cast<usize>(cy) * result.size.x + cx,
                              VisibleAt(run, point.x, point.y));
        const double expected = run.viewDepth[static_cast<usize>(point.y) * run.size.x + point.x];
        const double allowed = TerrainPickDepthRelative * expected + TerrainPickDepthAbsolute;
        const bool depth = result.depthValid && math::Abs(result.sceneDepth - expected) <= allowed;
        if (!depth) {
            printf("    scene TP probe %u depth: %.2f cm, the screen has %.2f cm\n", probe,
                   result.sceneDepth, expected);
        }

        depths = depths && depth;
    }

    printf("    scene TP point maps: %u cells compared (%u behind holes), %u mismatches\n",
           compared, holes, mismatches);
    check(compared >= TerrainPickMinCells && holes >= TerrainPickMinHoleCells && mismatches == 0,
          "scene TP point maps give the terrain component on screen and the wall behind its holes");
    check(centers, "scene TP point picks find each terrain component and the wall through a hole");
    check(depths, "scene TP point pick depths match the scene depth");
}

void CheckTerrainPickRects(const TerrainPickSceneReadback& run,
                           TerrainPickSceneCheck check) noexcept {
    const render::EditorPickResult& all = run.picks.results[TerrainPickSceneAllProbe];
    uint32 seen[TerrainPickSceneComponents] = {};
    bool known = true;
    for (const render::RenderTerrainId terrain : all.terrains) {
        const uint32 component = terrain.slot.index;
        known = known && component < TerrainPickSceneComponents &&
                terrain == TerrainPickSceneId(component);
        if (component < TerrainPickSceneComponents) {
            ++seen[component];
        }
    }

    for (const uint32 count : seen) {
        known = known && count == 1;
    }

    check(known && all.elements.IsEmpty() && all.instances.Size() == 1 &&
              all.instances[0] == render::RenderInstanceId{SlotHandle{0, 1}},
          "scene TP rectangle pick over the view collects every terrain component and the wall "
          "once");
    const render::EditorPickResult& inside = run.picks.results[TerrainPickSceneInsideProbe];
    check(inside.instances.IsEmpty() && inside.elements.IsEmpty() && inside.terrains.Size() == 1 &&
              inside.terrains[0] == TerrainPickSceneId(0),
          "scene TP rectangle pick inside one terrain component collects only it");
}

void CheckTerrainPickOutlines(const TerrainPickSceneReadback& run,
                              TerrainPickSceneCheck check) noexcept {
    const Color selection = render::ViewDesc{}.editorSelectionColor.ToSRGB();
    uint32 farChanged = 0;
    uint32 seams = 0;
    uint32 seamMisses = 0;
    uint32 silhouette = 0;
    uint32 silhouetteMisses = 0;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            const uint8 visible = VisibleAt(run, x, y);
            if (IsUniform(run, x, y, TerrainPickOutlineReach, true)) {
                const bool changed = memcmp(PixelOf(run, TerrainPickSceneActorStep, x, y),
                                            PixelOf(run, TerrainPickScenePlainStep, x, y),
                                            TerrainPickPixelBytes) != 0;
                farChanged += changed ? 1u : 0u;
                // 구멍 없는 component 사이의 경계다.
                const bool seam =
                    visible != TerrainPickSceneWall &&
                    (VisibleAt(run, x + 1, y) != visible || VisibleAt(run, x, y + 1) != visible);
                if (seam) {
                    ++seams;
                    seamMisses +=
                        HasColorNear(run, TerrainPickSceneComponentStep, x, y, selection) ? 0u : 1u;
                }

                continue;
            }

            // 바깥 윤곽이다(구멍 있는 component는 구멍 둘레도 윤곽이라 뺀다).
            if (visible == TerrainPickSceneWall || visible == TerrainPickSceneMasked ||
                IsUniform(run, x, y, 1, true)) {
                continue;
            }

            ++silhouette;
            silhouetteMisses +=
                HasColorNear(run, TerrainPickSceneActorStep, x, y, selection) ? 0u : 1u;
        }
    }

    printf("    scene TP outline: %u far pixels changed, %u seam pixels (%u misses), %u silhouette "
           "pixels (%u misses), passes %u / %u / %u\n",
           farChanged, seams, seamMisses, silhouette, silhouetteMisses, run.outlinePasses[0],
           run.outlinePasses[1], run.outlinePasses[2]);
    check(run.outlinePasses[TerrainPickScenePlainStep] == 0 &&
              run.outlinePasses[TerrainPickSceneActorStep] == 1 &&
              run.outlinePasses[TerrainPickSceneComponentStep] == 1,
          "scene TP draws the selection outline only while terrain is selected");
    check(farChanged == 0 && seams >= TerrainPickMinEdgePixels,
          "scene TP draws no outline between terrain components of one selected actor");
    check(silhouette >= TerrainPickMinEdgePixels && silhouetteMisses == 0,
          "scene TP outlines the terrain silhouette in the selection color");
    check(seams >= TerrainPickMinEdgePixels && seamMisses == 0,
          "scene TP outlines between terrain components that are selected separately");
}

} // namespace

render::RenderTerrainId TerrainPickSceneId(uint32 component) noexcept {
    return render::RenderTerrainId{SlotHandle{component, TerrainPickFirstGeneration + component}};
}

Mat4d TerrainPickSceneWallTransform(double cubeHalf) noexcept {
    return Mat4d::Scale(
               Vec3d(TerrainPickWallHalfDepth, TerrainPickWallHalfWidth, TerrainPickWallHalfWidth) /
               cubeHalf) *
           Mat4d::Translation(Vec3d(TerrainPickWallX, 0.0, 0.0));
}

render::TerrainRenderDesc TerrainPickSceneDesc(uint32 component, render::RenderHandle heightmap,
                                               Span<const render::RenderMaterialId> materials,
                                               Span<const uint8> lodToMaterial) noexcept {
    const uint32 cx = component % TerrainSceneComponentGrid;
    const uint32 cy = component / TerrainSceneComponentGrid;
    render::TerrainRenderDesc desc = TerrainSceneDesc(cx, cy, heightmap, materials, lodToMaterial);
    // local X는 위(+Z), Y는 +Y, 높이는 카메라 쪽(−X)이다. 행렬식이 양수라 윗면이 카메라를 본다.
    Mat4d placed = Mat4d::Identity();
    placed.At(0, 0) = 0.0;
    placed.At(0, 2) = TerrainPickQuad;
    placed.At(1, 1) = TerrainPickQuad;
    placed.At(2, 0) = -TerrainPickHeightScale;
    placed.At(2, 2) = 0.0;
    placed.At(3, 0) = TerrainPickX;
    placed.At(3, 1) =
        (static_cast<double>(cy * TerrainSceneComponentQuads) - TerrainPickHalfQuads) *
        TerrainPickQuad;
    placed.At(3, 2) =
        (static_cast<double>(cx * TerrainSceneComponentQuads) - TerrainPickHalfQuads) *
        TerrainPickQuad;
    desc.localToWorld = placed;
    desc.actorWorldPosition = Vec3d(TerrainPickX, 0.0, 0.0);
    const Vec3d extent = desc.localBounds.extent;
    desc.bounds.origin = placed.TransformPoint(desc.localBounds.center);
    desc.bounds.boxExtent = Vec3d(extent.z * TerrainPickHeightScale, extent.y * TerrainPickQuad,
                                  extent.x * TerrainPickQuad);
    desc.bounds.sphereRadius = desc.bounds.boxExtent.Length();
    desc.castShadow = false;
    desc.forcedLod =
        component == TerrainPickSceneCoarse ? desc.lastLodIndex : render::NoTerrainForcedLod;
    desc.editorFlags = TerrainPickSceneFlags(TerrainPickScenePlainStep, component);
    return desc;
}

uint32 TerrainPickSceneFlags(uint32 step, uint32 component) noexcept {
    if (step == TerrainPickScenePlainStep) {
        return 0;
    }

    const uint32 outline = step == TerrainPickSceneActorStep ? 0u : component;
    return render::RenderInstanceEditorSelected |
           (outline << render::RenderInstanceEditorOutlineShift);
}

bool FindTerrainPickPoints(Span<const uint8> depth, bool depth24,
                           TerrainPickSceneReadback& out) noexcept {
    const usize pixels = static_cast<usize>(out.size.x) * out.size.y;
    if (depth.Size() != pixels * sizeof(uint32) || !out.visible.TryResize(pixels) ||
        !out.viewDepth.TryResize(pixels)) {
        return false;
    }

    // component마다 화면에서 차지한 픽셀의 무게중심을 함께 구한다.
    Vec2d sums[TerrainPickSceneComponents];
    uint32 counts[TerrainPickSceneComponents] = {};
    for (int32 y = 0; y < out.size.y; ++y) {
        for (int32 x = 0; x < out.size.x; ++x) {
            const usize pixel = static_cast<usize>(y) * out.size.x + x;
            uint32 bits = 0;
            memcpy(&bits, depth.Data() + pixel * sizeof(bits), sizeof(bits));
            float value = 0.0f;
            memcpy(&value, &bits, sizeof(value));
            const double device = depth24 ? static_cast<double>(bits & TerrainPickDepth24Mask) /
                                                static_cast<double>(TerrainPickDepth24Mask)
                                          : static_cast<double>(value);
            const Vec4d clip((static_cast<double>(x) + 0.5) / out.size.x * 2.0 - 1.0,
                             1.0 - (static_cast<double>(y) + 0.5) / out.size.y * 2.0, device, 1.0);
            const Vec4d relative = out.view.clipToTranslatedWorld.TransformVector4(clip);
            const Vec3d world =
                Vec3d(relative.x, relative.y, relative.z) / relative.w + out.view.cameraLocation;
            // 카메라가 +X를 보므로 view 깊이는 X 차이다.
            const double viewDepth = world.x - out.view.cameraLocation.x;
            out.viewDepth[pixel] = static_cast<float>(viewDepth);
            const double localX = world.z / TerrainPickQuad + TerrainPickHalfQuads;
            const double localY = world.y / TerrainPickQuad + TerrainPickHalfQuads;
            // 깊이 0(아무것도 없음)은 무한히 멀어 비교가 벽 쪽으로 간다.
            if (!(viewDepth < TerrainPickWallViewDepth)) {
                out.visible[pixel] = TerrainPickSceneWall;
                continue;
            }

            const uint32 component = (localX < TerrainPickHalfQuads ? 0u : 1u) +
                                     (localY < TerrainPickHalfQuads ? 0u : 2u);
            out.visible[pixel] = static_cast<uint8>(component);
            sums[component] += Vec2d(x, y);
            ++counts[component];
        }
    }

    for (uint32 probe = 0; probe < TerrainPickScenePointCount; ++probe) {
        const bool hole = probe == TerrainPickSceneHoleProbe;
        const uint32 component = hole ? TerrainPickSceneMasked : probe;
        const uint8 wanted = hole ? TerrainPickSceneWall : static_cast<uint8>(component);
        if (counts[component] == 0) {
            return false;
        }

        const Vec2d center = sums[component] / static_cast<double>(counts[component]);
        double best = -1.0;
        for (int32 y = render::EditorPickRadius; y + render::EditorPickRadius < out.size.y; ++y) {
            for (int32 x = render::EditorPickRadius; x + render::EditorPickRadius < out.size.x;
                 ++x) {
                const Vec2d offset = Vec2d(x, y) - center;
                const double distance = offset.x * offset.x + offset.y * offset.y;
                if (VisibleAt(out, x, y) == wanted && (best < 0.0 || distance < best) &&
                    IsUniform(out, x, y, 1, false)) {
                    best = distance;
                    out.points[probe] = IntVec2(x, y);
                }
            }
        }

        if (best < 0.0) {
            printf("    scene TP finds no pixel for probe %u\n", probe);
            return false;
        }
    }

    return true;
}

void CheckTerrainPickScene(const TerrainPickSceneReadback& run,
                           TerrainPickSceneCheck check) noexcept {
    const usize bytes = static_cast<usize>(run.size.x) * run.size.y * TerrainPickPixelBytes;
    bool present = run.present && bytes > 0;
    for (const Array<uint8>& display : run.displays) {
        present = present && display.Size() == bytes;
    }

    for (const bool received : run.picks.received) {
        present = present && received;
    }

    check(present, "scene TP renders its frames and receives every pick result");
    if (!present) {
        return;
    }

    CheckTerrainPickPoints(run, check);
    CheckTerrainPickRects(run, check);
    CheckTerrainPickOutlines(run, check);
}

} // namespace sandbox
