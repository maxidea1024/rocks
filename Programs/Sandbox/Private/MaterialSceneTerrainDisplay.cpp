#include "MaterialSceneTerrainDisplay.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

#include <stdio.h>
#include <string.h>

// 장면 TE(지형 편집 표시 — Docs/Design/Renderer 45.2.14절 TNR5) 배치와 대조다.
namespace sandbox {

using namespace rocks;

namespace {

using Mode = TerrainDisplaySceneMode;

// 세워 놓은 지형의 x와 칸 하나의 크기, 벽 앞면의 x와 벽 큐브의 반 변(cm)이다.
constexpr double TerrainDisplayX = 380.0;
constexpr double TerrainDisplayQuad = 16.0;
constexpr double TerrainDisplayWallX = 540.0;
constexpr double TerrainDisplayWallHalf = 300.0;

// 머티리얼 원본의 opacity(M_Translucent, M_AlphaComposite)와 색(M_UnlitConstant, M_Masked)이다.
constexpr double TerrainDisplayFirstOpacity = 0.35;
constexpr double TerrainDisplaySecondOpacity = 0.6;
const Vec3d TerrainDisplaySolidColor(0.25, 0.5, 0.75);
const Vec3d TerrainDisplayMaskedColor(0.9, 0.3, 0.1);
// 값 허용(half 반올림 몇 번 — 절대 + 상대)과, 다른 값으로 보는 차(허용의 배수)다.
constexpr double TerrainDisplayAbsoluteTolerance = 2.0e-3;
constexpr double TerrainDisplayRelativeTolerance = 4.0e-3;
constexpr double TerrainDisplayDifferentScale = 4.0;
// 헛통과를 막는 픽셀 수 하한이다.
constexpr uint32 TerrainDisplayMinPixels = 256;
constexpr usize TerrainDisplayPixelBytes = 4 * sizeof(uint16);
constexpr uint32 TerrainDisplayPrinted = 4;
constexpr usize TerrainDisplayMessageBytes = 192;

const char* const TerrainDisplayViewNames[TerrainDisplaySceneViewCount] = {
    "editor Forward+", "editor Deferred", "game"};
const char* const TerrainDisplayModeNames[TerrainDisplaySceneModeCount] = {
    "original",          "no shadow",      "solid base",        "masked base",
    "first overlay",     "second overlay", "first then second", "second then first",
    "wireframe overlay", "cleared"};

Vec3d DisplayPixelAt(const Array<uint8>& bytes, usize pixel) noexcept {
    uint16 half[3] = {};
    memcpy(half, bytes.Data() + pixel * TerrainDisplayPixelBytes, sizeof(half));
    return Vec3d(Float16{half[0]}.ToFloat(), Float16{half[1]}.ToFloat(),
                 Float16{half[2]}.ToFloat());
}

// 채널마다 차가 (absolute + relative × 큰 쪽) × scale 이하인가다.
bool DisplayNear(const Vec3d& a, const Vec3d& b, double scale = 1.0) noexcept {
    const double left[3] = {a.x, a.y, a.z};
    const double right[3] = {b.x, b.y, b.z};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double size = math::Max(math::Abs(left[channel]), math::Abs(right[channel]));
        const double allowed =
            (TerrainDisplayAbsoluteTolerance + TerrainDisplayRelativeTolerance * size) * scale;
        // NaN이면 비교가 거짓이라 실패로 센다.
        if (!(math::Abs(left[channel] - right[channel]) <= allowed)) {
            return false;
        }
    }

    return true;
}

// 판 하나의 어긋난 픽셀을 세고 처음 몇 개를 출력한다.
struct DisplayMismatches {
    uint32 count = 0;

    void Add(uint32 view, Mode mode, usize pixel, int32 width, const Vec3d& actual,
             const Vec3d& expected) noexcept {
        if (count++ < TerrainDisplayPrinted) {
            printf("    scene TE %s %s at (%d, %d): (%.4f, %.4f, %.4f), expected (%.4f, %.4f, "
                   "%.4f)\n",
                   TerrainDisplayViewNames[view], TerrainDisplayModeNames[static_cast<usize>(mode)],
                   static_cast<int>(pixel % static_cast<usize>(width)),
                   static_cast<int>(pixel / static_cast<usize>(width)), actual.x, actual.y,
                   actual.z, expected.x, expected.y, expected.z);
        }
    }
};

void CheckDisplayPart(TerrainDisplaySceneCheck check, uint32 view, bool good,
                      const char* what) noexcept {
    char message[TerrainDisplayMessageBytes];
    snprintf(message, sizeof(message), "scene TE %s %s", TerrainDisplayViewNames[view], what);
    check(good, message);
}

void CheckDisplayEditorView(const Array<TerrainDisplaySceneReadback>& runs, uint32 view,
                            bool wireframeFill, TerrainDisplaySceneCheck check) noexcept {
    const IntVec2 size = runs[0].size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    DisplayMismatches outside;
    DisplayMismatches solid;
    DisplayMismatches ordered;
    DisplayMismatches wire;
    DisplayMismatches cleared;
    uint32 covered = 0;
    uint32 shadowed = 0;
    uint32 maskedSolid = 0;
    uint32 maskedHoles = 0;
    uint32 orderSensitive = 0;
    uint32 lines = 0;
    uint32 betweenLines = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const auto at = [&](Mode mode) noexcept {
            return DisplayPixelAt(runs[static_cast<usize>(mode)].colors[view], pixel);
        };
        const Vec3d original = at(Mode::Original);
        const Vec3d first = at(Mode::FirstOverlay);
        const Vec3d second = at(Mode::SecondOverlay);
        const Vec3d wired = at(Mode::WireOverlay);
        if (!DisplayNear(at(Mode::Cleared), original)) {
            cleared.Add(view, Mode::Cleared, pixel, size.x, at(Mode::Cleared), original);
        }

        // First는 지형 픽셀을 모두 덮는다. 그 밖의 픽셀은 표시와 상관없이 기준과 같아야 한다.
        if (DisplayNear(first, original, TerrainDisplayDifferentScale)) {
            const Mode displays[] = {Mode::SolidBase,       Mode::MaskedBase,
                                     Mode::FirstOverlay,    Mode::SecondOverlay,
                                     Mode::FirstThenSecond, Mode::SecondThenFirst,
                                     Mode::WireOverlay};
            for (const Mode mode : displays) {
                if (!DisplayNear(at(mode), original)) {
                    outside.Add(view, mode, pixel, size.x, at(mode), original);
                }
            }

            const Vec3d lit = at(Mode::NoShadow);
            shadowed +=
                lit.x > original.x && !DisplayNear(lit, original, TerrainDisplayDifferentScale)
                    ? 1u
                    : 0u;
            continue;
        }

        ++covered;
        const Vec3d solidColor = at(Mode::SolidBase);
        if (!DisplayNear(solidColor, TerrainDisplaySolidColor)) {
            solid.Add(view, Mode::SolidBase, pixel, size.x, solidColor, TerrainDisplaySolidColor);
        }

        const bool maskedFilled = DisplayNear(at(Mode::MaskedBase), TerrainDisplayMaskedColor);
        maskedSolid += maskedFilled ? 1u : 0u;
        maskedHoles += maskedFilled ? 0u : 1u;
        // 한 층만 그린 결과는 색 + 뒤 × (1 − opacity)다. 뒤를 바꿔 두 층의 값을 구한다.
        const double firstThrough = 1.0 - TerrainDisplayFirstOpacity;
        const double secondThrough = 1.0 - TerrainDisplaySecondOpacity;
        const Vec3d firstThenSecond = second + (first - original) * secondThrough;
        const Vec3d secondThenFirst = first + (second - original) * firstThrough;
        if (!DisplayNear(at(Mode::FirstThenSecond), firstThenSecond, 2.0)) {
            ordered.Add(view, Mode::FirstThenSecond, pixel, size.x, at(Mode::FirstThenSecond),
                        firstThenSecond);
        }

        if (!DisplayNear(at(Mode::SecondThenFirst), secondThenFirst, 2.0)) {
            ordered.Add(view, Mode::SecondThenFirst, pixel, size.x, at(Mode::SecondThenFirst),
                        secondThenFirst);
        }

        orderSensitive +=
            DisplayNear(firstThenSecond, secondThenFirst, TerrainDisplayDifferentScale) ? 0u : 1u;
        const bool line = DisplayNear(wired, first);
        const bool between = DisplayNear(wired, original);
        lines += line ? 1u : 0u;
        betweenLines += between ? 1u : 0u;
        if (!line && !between) {
            wire.Add(view, Mode::WireOverlay, pixel, size.x, wired, original);
        }
    }

    printf("    scene TE %s pixels: terrain %u, shadow beside it %u, masked base %u + holes %u, "
           "wireframe lines %u\n",
           TerrainDisplayViewNames[view], covered, shadowed, maskedSolid, maskedHoles, lines);
    CheckDisplayPart(check, view,
                     covered >= TerrainDisplayMinPixels && shadowed >= TerrainDisplayMinPixels,
                     "shows the terrain and its shadow beside it");
    CheckDisplayPart(check, view, outside.count == 0,
                     "keeps the shadow and every pixel outside the terrain");
    CheckDisplayPart(check, view, solid.count == 0, "draws the replaced base material");
    CheckDisplayPart(check, view,
                     maskedSolid >= TerrainDisplayMinPixels &&
                         maskedHoles >= TerrainDisplayMinPixels,
                     "draws a masked replaced base with its holes");
    CheckDisplayPart(check, view, ordered.count == 0 && orderSensitive >= TerrainDisplayMinPixels,
                     "blends two overlays in the list order");
    CheckDisplayPart(check, view,
                     wire.count == 0 && (wireframeFill ? lines >= TerrainDisplayMinPixels &&
                                                             betweenLines >= TerrainDisplayMinPixels
                                                       : lines == 0),
                     wireframeFill ? "draws the wireframe overlay as lines on the surface"
                                   : "leaves the wireframe overlay out without the device feature");
    CheckDisplayPart(check, view, cleared.count == 0, "returns to the original when cleared");
}

void CheckDisplayGameView(const Array<TerrainDisplaySceneReadback>& runs,
                          TerrainDisplaySceneCheck check) noexcept {
    const uint32 view = TerrainDisplaySceneGameView;
    const IntVec2 size = runs[0].size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    DisplayMismatches changed;
    for (uint32 index = 0; index < TerrainDisplaySceneModeCount; ++index) {
        const Mode mode = static_cast<Mode>(index);
        if (mode == Mode::NoShadow) {
            continue;
        }

        for (usize pixel = 0; pixel < pixels; ++pixel) {
            const Vec3d expected = DisplayPixelAt(runs[0].colors[view], pixel);
            const Vec3d actual = DisplayPixelAt(runs[index].colors[view], pixel);
            if (!DisplayNear(actual, expected)) {
                changed.Add(view, mode, pixel, size.x, actual, expected);
            }
        }
    }

    CheckDisplayPart(check, view, changed.count == 0, "view never shows the editor display");
}

} // namespace

TerrainDisplaySceneDisplay
TerrainDisplaySceneDisplayOf(TerrainDisplaySceneMode mode,
                             const TerrainDisplaySceneMaterials& materials) noexcept {
    TerrainDisplaySceneDisplay display;
    if (mode == Mode::SolidBase || mode == Mode::MaskedBase) {
        display.base = mode == Mode::SolidBase ? materials.solid : materials.masked;
        display.baseCount = 1;
    }

    const auto add = [&](render::RenderMaterialId material, bool wireframe) noexcept {
        display.overlays[display.overlayCount++] =
            render::TerrainEditorOverlay{material, wireframe};
    };
    if (mode == Mode::FirstOverlay || mode == Mode::FirstThenSecond || mode == Mode::WireOverlay) {
        add(materials.first, mode == Mode::WireOverlay);
    }

    if (mode == Mode::SecondOverlay || mode == Mode::FirstThenSecond ||
        mode == Mode::SecondThenFirst) {
        add(materials.second, false);
    }

    if (mode == Mode::SecondThenFirst) {
        add(materials.first, false);
    }

    return display;
}

Mat4d TerrainDisplaySceneWall(double cubeHalf) noexcept {
    const double scale = TerrainDisplayWallHalf / cubeHalf;
    return Mat4d::Scale(Vec3d(scale, scale, scale)) *
           Mat4d::Translation(Vec3d(TerrainDisplayWallX + TerrainDisplayWallHalf, 0.0, 0.0));
}

render::TerrainRenderDesc TerrainDisplaySceneDesc(TerrainDisplaySceneMode mode,
                                                  render::RenderHandle heightmap,
                                                  Span<const render::RenderMaterialId> materials,
                                                  Span<const uint8> lodToMaterial) noexcept {
    render::TerrainRenderDesc desc = TerrainSceneDesc(0, 0, heightmap, materials, lodToMaterial);
    PlaceTerrainSceneUpright(Vec3d(TerrainDisplayX, 0.0, 0.0), TerrainDisplayQuad, desc);
    desc.castShadow = mode != Mode::NoShadow;
    // wireframe 선의 간격이 정해지도록 LOD를 고정한다.
    desc.forcedLod = 0;
    return desc;
}

void CheckTerrainDisplayScene(const Array<TerrainDisplaySceneReadback>& runs, bool wireframeFill,
                              TerrainDisplaySceneCheck check) noexcept {
    bool present = runs.Size() == TerrainDisplaySceneModeCount;
    for (uint32 index = 0; present && index < TerrainDisplaySceneModeCount; ++index) {
        const TerrainDisplaySceneReadback& run = runs[index];
        const usize bytes = static_cast<usize>(run.size.x) * run.size.y * TerrainDisplayPixelBytes;
        present = run.present && run.size == runs[0].size && bytes > 0;
        for (const Array<uint8>& colors : run.colors) {
            present = present && colors.Size() == bytes;
        }
    }

    check(present, "scene TE reads back every run");
    if (!present) {
        return;
    }

    for (uint32 view = 0; view < TerrainDisplaySceneGameView; ++view) {
        CheckDisplayEditorView(runs, view, wireframeFill, check);
    }

    CheckDisplayGameView(runs, check);
}

} // namespace sandbox
