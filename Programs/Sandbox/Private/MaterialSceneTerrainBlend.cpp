#include "MaterialSceneTerrainBlend.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

#include <stdio.h>
#include <string.h>

// 장면 TB(투명·굴절·물 지형 — Docs/Design/Renderer 45.2.12절 TNR1d2) 배치와 대조다.
namespace sandbox {

namespace {

using Mode = TerrainBlendSceneMode;
using BlendPixels = rocks::Array<rocks::uint8>;

// 큐브의 중심과 반 변(cm)이다: 뒤 큐브, 먼 메시, 가까운 메시. 화면에서 먼 메시가 가장 작아 셋이
// 모두 덮는 픽셀은 먼 메시의 픽셀이다.
struct TerrainBlendBox {
    double x = 0.0;
    double half = 0.0;
};

constexpr TerrainBlendBox TerrainBlendBoxes[TerrainBlendSceneMeshCount] = {
    {600.0, 60.0}, {480.0, 30.0}, {280.0, 25.0}};
// 세워 놓은 지형의 x와 칸 하나의 크기(cm)다. 두 자리의 화면 크기가 같다(카메라 거리 280과 90).
constexpr double TerrainBlendMiddleX = 380.0;
constexpr double TerrainBlendMiddleQuad = 10.0;
constexpr double TerrainBlendFrontX = 190.0;
constexpr double TerrainBlendFrontQuad = TerrainBlendMiddleQuad * 90.0 / 280.0;

// 머티리얼 원본의 opacity다(M_Translucent, M_AlphaComposite).
constexpr double TerrainBlendTerrainOpacity = 0.35;
constexpr double TerrainBlendMeshOpacity = 0.6;
// 값 허용(half 반올림 몇 번 — 절대 + 상대)과, 덮은 픽셀로 보는 차(절대 허용의 배수)다.
constexpr double TerrainBlendAbsoluteTolerance = 2.0e-3;
constexpr double TerrainBlendRelativeTolerance = 4.0e-3;
constexpr double TerrainBlendCoveredScale = 4.0;
// 헛통과를 막는 픽셀 수 하한이다.
constexpr rocks::uint32 TerrainBlendMinPixels = 256;
constexpr rocks::usize TerrainBlendPixelBytes = 4 * sizeof(rocks::uint16);
constexpr rocks::uint32 TerrainBlendPrinted = 4;
constexpr rocks::usize TerrainBlendMessageBytes = 192;

const char* const TerrainBlendViewNames[TerrainBlendSceneViewCount] = {"Forward+", "Deferred"};

rocks::Vec4d BlendPixelAt(const BlendPixels& bytes, rocks::usize pixel) noexcept {
    rocks::uint16 half[4] = {};
    memcpy(half, bytes.Data() + pixel * TerrainBlendPixelBytes, sizeof(half));
    return rocks::Vec4d(rocks::Float16{half[0]}.ToFloat(), rocks::Float16{half[1]}.ToFloat(),
                        rocks::Float16{half[2]}.ToFloat(), rocks::Float16{half[3]}.ToFloat());
}

// 채널마다 차가 absolute + relative × 큰 쪽 이하인가다.
bool BlendNear(const rocks::Vec4d& a, const rocks::Vec4d& b, double scale = 1.0) noexcept {
    const double left[4] = {a.x, a.y, a.z, a.w};
    const double right[4] = {b.x, b.y, b.z, b.w};
    for (rocks::uint32 channel = 0; channel < 4; ++channel) {
        const double size =
            rocks::math::Max(rocks::math::Abs(left[channel]), rocks::math::Abs(right[channel]));
        const double allowed =
            (TerrainBlendAbsoluteTolerance + TerrainBlendRelativeTolerance * size) * scale;
        // NaN이면 비교가 거짓이라 실패로 센다.
        if (!(rocks::math::Abs(left[channel] - right[channel]) <= allowed)) {
            return false;
        }
    }

    return true;
}

// 한 층만 그린 판에서 얻은 그 픽셀의 층이다: 결과 = color + 뒤 × through.
struct BlendLayer {
    rocks::Vec4d color;
    double through = 1.0;
    bool covered = false;
};

BlendLayer LayerOf(const rocks::Vec4d& empty, const rocks::Vec4d& alone, double opacity) noexcept {
    BlendLayer layer;
    layer.covered = !BlendNear(alone, empty, TerrainBlendCoveredScale);
    if (layer.covered) {
        layer.through = 1.0 - opacity;
        layer.color = alone - empty * layer.through;
    }

    return layer;
}

// 층 셋을 앞에서부터 차례로 겹친 값이다.
rocks::Vec4d Compose(const rocks::Vec4d& empty, const BlendLayer& first, const BlendLayer& second,
                     const BlendLayer& third) noexcept {
    rocks::Vec4d value = first.color + empty * first.through;
    value = second.color + value * second.through;
    return third.color + value * third.through;
}

// 판 하나의 어긋난 픽셀을 세고 처음 몇 개를 출력한다.
struct BlendMismatches {
    rocks::uint32 count = 0;

    void Add(const char* view, const char* what, rocks::usize pixel, rocks::int32 width,
             const rocks::Vec4d& actual, const rocks::Vec4d& expected) noexcept {
        if (count++ < TerrainBlendPrinted) {
            printf("    scene TB %s %s at (%d, %d): (%.4f, %.4f, %.4f, %.4f), expected (%.4f, "
                   "%.4f, %.4f, %.4f)\n",
                   view, what, static_cast<int>(pixel % static_cast<rocks::usize>(width)),
                   static_cast<int>(pixel / static_cast<rocks::usize>(width)), actual.x, actual.y,
                   actual.z, actual.w, expected.x, expected.y, expected.z, expected.w);
        }
    }
};

void CheckBlendView(const rocks::Array<TerrainBlendSceneReadback>& runs, rocks::uint32 view,
                    TerrainBlendSceneCheck check) noexcept {
    const char* name = TerrainBlendViewNames[view];
    const rocks::IntVec2 size = runs[0].size;
    const rocks::usize pixels = static_cast<rocks::usize>(size.x) * size.y;
    // 섞인 판(순서 — 거리 가운데, 거리 앞, 낮은 우선순위)이다.
    constexpr rocks::uint32 OrderCount = 3;
    const char* const orderNames[OrderCount] = {
        "blends the terrain between the two meshes by distance",
        "blends the nearest terrain last at equal priority",
        "blends the nearest terrain first at a lower priority"};
    BlendMismatches orders[OrderCount];
    rocks::uint32 orderSensitive[OrderCount] = {};
    BlendMismatches held;
    BlendMismatches refracted;
    BlendMismatches water;
    BlendMismatches waterHeld;
    rocks::uint32 allCovered = 0;
    rocks::uint32 terrainOnBox = 0;
    rocks::uint32 terrainOnSky = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        const auto at = [&](Mode mode) noexcept {
            return BlendPixelAt(runs[static_cast<rocks::usize>(mode)].colors[view], pixel);
        };
        const rocks::Vec4d empty = at(Mode::Empty);
        const BlendLayer farMesh = LayerOf(empty, at(Mode::FarMesh), TerrainBlendMeshOpacity);
        const BlendLayer nearMesh = LayerOf(empty, at(Mode::NearMesh), TerrainBlendMeshOpacity);
        const BlendLayer middle =
            LayerOf(empty, at(Mode::MiddleTerrain), TerrainBlendTerrainOpacity);
        const BlendLayer front = LayerOf(empty, at(Mode::FrontTerrain), TerrainBlendTerrainOpacity);
        // 판마다 기대하는 값과 지형 자리만 바꾼 두 값이다.
        const rocks::Vec4d actual[OrderCount] = {
            at(Mode::MiddleByDistance), at(Mode::FrontByDistance), at(Mode::FrontLowPriority)};
        const rocks::Vec4d middleOrders[OrderCount] = {Compose(empty, farMesh, middle, nearMesh),
                                                       Compose(empty, farMesh, nearMesh, middle),
                                                       Compose(empty, middle, farMesh, nearMesh)};
        const rocks::Vec4d frontOrders[OrderCount] = {Compose(empty, farMesh, nearMesh, front),
                                                      Compose(empty, front, farMesh, nearMesh),
                                                      Compose(empty, farMesh, front, nearMesh)};
        const rocks::Vec4d expected[OrderCount] = {middleOrders[0], frontOrders[0], frontOrders[1]};
        const rocks::Vec4d others[OrderCount][2] = {{middleOrders[1], middleOrders[2]},
                                                    {frontOrders[1], frontOrders[2]},
                                                    {frontOrders[0], frontOrders[2]}};
        const bool meshes = farMesh.covered && nearMesh.covered;
        allCovered += meshes && middle.covered && front.covered ? 1u : 0u;
        for (rocks::uint32 order = 0; order < OrderCount; ++order) {
            if (!BlendNear(actual[order], expected[order], 2.0)) {
                orders[order].Add(name, "order", pixel, size.x, actual[order], expected[order]);
            }

            const bool terrain = order == 0 ? middle.covered : front.covered;
            if (meshes && terrain &&
                !BlendNear(actual[order], others[order][0], TerrainBlendCoveredScale) &&
                !BlendNear(actual[order], others[order][1], TerrainBlendCoveredScale)) {
                ++orderSensitive[order];
            }
        }

        // 지형이 덮은 픽셀 가운데 뒤가 큐브(알파 0)인 것과 하늘(알파 1)인 것이다.
        terrainOnBox += middle.covered && empty.w == 0.0 ? 1u : 0u;
        terrainOnSky += middle.covered && empty.w == 1.0 ? 1u : 0u;
        const rocks::Vec4d hole(0.0, 0.0, 0.0, 1.0);
        const double through = 1.0 - TerrainBlendTerrainOpacity;
        const rocks::Vec4d heldExpected =
            middle.covered ? rocks::Vec4d(empty.x * through, empty.y * through, empty.z * through,
                                          empty.w * through + TerrainBlendTerrainOpacity)
                           : empty;
        const rocks::Vec4d heldActual = at(Mode::TranslucentHoldout);
        if (!BlendNear(heldActual, heldExpected)) {
            held.Add(name, "holdout", pixel, size.x, heldActual, heldExpected);
        }

        const rocks::Vec4d holeExpected = middle.covered ? hole : empty;
        const rocks::Vec4d refractedActual = at(Mode::RefractionHoldout);
        if (!BlendNear(refractedActual, holeExpected)) {
            refracted.Add(name, "refraction holdout", pixel, size.x, refractedActual, holeExpected);
        }

        // 물은 불투명이라 알파가 0이다. 색은 덮었는지만 본다.
        const rocks::Vec4d waterActual = at(Mode::Water);
        const bool waterGood = middle.covered
                                   ? waterActual.w == 0.0 &&
                                         !BlendNear(waterActual, empty, TerrainBlendCoveredScale) &&
                                         waterActual.x >= 0.0 && waterActual.y >= 0.0 &&
                                         waterActual.z >= 0.0
                                   : BlendNear(waterActual, empty);
        if (!waterGood) {
            water.Add(name, "water", pixel, size.x, waterActual, empty);
        }

        const rocks::Vec4d waterHeldActual = at(Mode::WaterHoldout);
        if (!BlendNear(waterHeldActual, holeExpected)) {
            waterHeld.Add(name, "water holdout", pixel, size.x, waterHeldActual, holeExpected);
        }
    }

    printf("    scene TB %s pixels: all layers %u, terrain over box %u, over sky %u\n", name,
           allCovered, terrainOnBox, terrainOnSky);
    char message[TerrainBlendMessageBytes];
    snprintf(message, sizeof(message), "scene TB %s covers enough pixels of every kind", name);
    check(allCovered >= TerrainBlendMinPixels && terrainOnBox >= TerrainBlendMinPixels &&
              terrainOnSky >= TerrainBlendMinPixels,
          message);
    for (rocks::uint32 order = 0; order < OrderCount; ++order) {
        snprintf(message, sizeof(message), "scene TB %s %s", name, orderNames[order]);
        check(orders[order].count == 0 && orderSensitive[order] >= TerrainBlendMinPixels, message);
    }

    const BlendMismatches* const results[] = {&held, &refracted, &water, &waterHeld};
    const char* const resultNames[] = {
        "translucent terrain holdout removes the color and holds out its opacity",
        "refracting terrain holdout covers fully",
        "water terrain covers the terrain pixels and nothing else",
        "water terrain holdout punches the terrain out"};
    for (rocks::uint32 index = 0; index < 4; ++index) {
        snprintf(message, sizeof(message), "scene TB %s %s", name, resultNames[index]);
        check(results[index]->count == 0, message);
    }
}

} // namespace

TerrainBlendSceneOptions TerrainBlendSceneOptionsOf(TerrainBlendSceneMode mode) noexcept {
    TerrainBlendSceneOptions options;
    options.terrain = mode != Mode::Empty && mode != Mode::FarMesh && mode != Mode::NearMesh;
    options.farMesh = mode == Mode::FarMesh || mode == Mode::MiddleByDistance ||
                      mode == Mode::FrontByDistance || mode == Mode::FrontLowPriority;
    options.nearMesh = mode == Mode::NearMesh || (options.farMesh && mode != Mode::FarMesh);
    options.front = mode == Mode::FrontTerrain || mode == Mode::FrontByDistance ||
                    mode == Mode::FrontLowPriority;
    options.priority = mode == Mode::FrontLowPriority ? -1 : 0;
    options.holdout = mode == Mode::TranslucentHoldout || mode == Mode::RefractionHoldout ||
                      mode == Mode::WaterHoldout;
    options.separated = mode == Mode::RefractionHoldout;
    if (mode == Mode::RefractionHoldout) {
        options.material = TerrainBlendSceneMaterial::Refraction;
    } else if (mode == Mode::Water || mode == Mode::WaterHoldout) {
        options.material = TerrainBlendSceneMaterial::Water;
    }

    return options;
}

rocks::Mat4d TerrainBlendSceneMesh(rocks::uint32 index, double cubeHalf) noexcept {
    const TerrainBlendBox& box = TerrainBlendBoxes[index];
    const double scale = box.half / cubeHalf;
    return rocks::Mat4d::Scale(rocks::Vec3d(scale, scale, scale)) *
           rocks::Mat4d::Translation(rocks::Vec3d(box.x, 0.0, 0.0));
}

rocks::render::TerrainRenderDesc
TerrainBlendSceneDesc(const TerrainBlendSceneOptions& options,
                      rocks::render::RenderHandle heightmap,
                      rocks::Span<const rocks::render::RenderMaterialId> materials,
                      rocks::Span<const rocks::uint8> lodToMaterial) noexcept {
    rocks::render::TerrainRenderDesc desc =
        TerrainSceneDesc(0, 0, heightmap, materials, lodToMaterial);
    const double quad = options.front ? TerrainBlendFrontQuad : TerrainBlendMiddleQuad;
    const rocks::Vec3d center(options.front ? TerrainBlendFrontX : TerrainBlendMiddleX, 0.0, 0.0);
    // local X는 위(+Z), Y는 +Y, 높이는 카메라 쪽(−X)이다. 행렬식이 양수라 윗면이 카메라를 본다.
    rocks::Mat4d placed = rocks::Mat4d::Identity();
    placed.At(0, 0) = 0.0;
    placed.At(0, 2) = quad;
    placed.At(1, 1) = quad;
    placed.At(2, 0) = -quad;
    placed.At(2, 2) = 0.0;
    const rocks::Vec3d local = desc.localBounds.center;
    const rocks::Vec3d origin =
        center - rocks::Vec3d(-local.z * quad, local.y * quad, local.x * quad);
    placed.At(3, 0) = origin.x;
    placed.At(3, 1) = origin.y;
    placed.At(3, 2) = origin.z;
    desc.localToWorld = placed;
    desc.actorWorldPosition = origin;
    const rocks::Vec3d extent = desc.localBounds.extent;
    desc.bounds.origin = center;
    desc.bounds.boxExtent = rocks::Vec3d(extent.z, extent.y, extent.x) * quad;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * quad;
    desc.visibleInMainPass = options.terrain;
    desc.castShadow = false;
    desc.holdout = options.holdout;
    desc.translucencySortPriority = options.priority;
    return desc;
}

void CheckTerrainBlendScene(const rocks::Array<TerrainBlendSceneReadback>& runs,
                            TerrainBlendSceneCheck check) noexcept {
    bool present = runs.Size() == TerrainBlendSceneModeCount;
    for (rocks::uint32 index = 0; present && index < TerrainBlendSceneModeCount; ++index) {
        const TerrainBlendSceneReadback& run = runs[index];
        const rocks::usize bytes =
            static_cast<rocks::usize>(run.size.x) * run.size.y * TerrainBlendPixelBytes;
        present = run.present && run.size == runs[0].size && bytes > 0;
        for (const BlendPixels& colors : run.colors) {
            present = present && colors.Size() == bytes;
        }
    }

    check(present, "scene TB reads back every run");
    if (!present) {
        return;
    }

    for (rocks::uint32 view = 0; view < TerrainBlendSceneViewCount; ++view) {
        CheckBlendView(runs, view, check);
    }
}

} // namespace sandbox
