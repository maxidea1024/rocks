#include "MaterialSceneTerrainDisplay.h"

#include "MaterialSceneTerrainContent.h"

#include <Base/InitializerList.h>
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
// wireframe 선이 한 픽셀에 겹칠 수 있는 횟수다. 꼭짓점에 삼각형 여섯이 모이고 삼각형마다 모서리
// 둘이 지난다.
constexpr uint32 TerrainDisplayMaxLineLayers = 12;
constexpr uint32 TerrainDisplayPrinted = 4;
constexpr usize TerrainDisplayMessageBytes = 192;

const char* const TerrainDisplayViewNames[TerrainDisplaySceneViewCount] = {
    "editor Forward+", "editor Deferred", "game", "editor wireframe view"};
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

// First를 한 번 덮은 값(first)과 기준(original)에서, 한 번 이상 겹친 값 가운데 wired와 같은 것이
// 있는가다. n번 겹치면 기준 + (색 - 기준) × (1 - (1 - opacity)^n)이다.
bool DisplayLineNear(const Vec3d& wired, const Vec3d& original, const Vec3d& first) noexcept {
    const Vec3d full = (first - original) * (1.0 / TerrainDisplayFirstOpacity);
    double through = 1.0;
    for (uint32 layer = 0; layer < TerrainDisplayMaxLineLayers; ++layer) {
        through *= 1.0 - TerrainDisplayFirstOpacity;
        if (DisplayNear(wired, original + full * (1.0 - through), 2.0)) {
            return true;
        }
    }

    return false;
}

// pixel이나 그 이웃 여덟 가운데 First가 덮은 지형 픽셀이 있는가다.
bool DisplayTouchesTerrain(const TerrainDisplaySceneReadback& original,
                           const TerrainDisplaySceneReadback& first, uint32 view,
                           usize pixel) noexcept {
    const IntVec2 size = original.size;
    const int32 x = static_cast<int32>(pixel % static_cast<usize>(size.x));
    const int32 y = static_cast<int32>(pixel / static_cast<usize>(size.x));
    for (int32 row = math::Max(y - 1, 0); row <= math::Min(y + 1, size.y - 1); ++row) {
        for (int32 column = math::Max(x - 1, 0); column <= math::Min(x + 1, size.x - 1); ++column) {
            const usize at = static_cast<usize>(row) * size.x + column;
            if (!DisplayNear(DisplayPixelAt(first.colors[view], at),
                             DisplayPixelAt(original.colors[view], at),
                             TerrainDisplayDifferentScale)) {
                return true;
            }
        }
    }

    return false;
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
                                     Mode::FirstThenSecond, Mode::SecondThenFirst};
            for (const Mode mode : displays) {
                if (!DisplayNear(at(mode), original)) {
                    outside.Add(view, mode, pixel, size.x, at(mode), original);
                }
            }

            // 가장자리의 선은 지형이 덮지 않는 이웃 픽셀에도 그려진다.
            if (!DisplayNear(wired, original) &&
                !(wireframeFill &&
                  DisplayTouchesTerrain(runs[0], runs[static_cast<usize>(Mode::FirstOverlay)], view,
                                        pixel))) {
                outside.Add(view, Mode::WireOverlay, pixel, size.x, wired, original);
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
        const bool between = DisplayNear(wired, original);
        const bool line = !between && DisplayLineNear(wired, original, first);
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

// Wireframe 보기다. 어느 픽셀이 지형인지는 같은 카메라의 첫 editor view에서 얻는다. First는
// Unlit이므로 더하는 색도 그 view와 같다.
void CheckDisplayWireframeView(const Array<TerrainDisplaySceneReadback>& runs,
                               TerrainDisplaySceneCheck check) noexcept {
    const uint32 view = TerrainDisplaySceneWireframeView;
    const IntVec2 size = runs[0].size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    const auto at = [&](Mode mode, uint32 from, usize pixel) noexcept {
        return DisplayPixelAt(runs[static_cast<usize>(mode)].colors[from], pixel);
    };
    DisplayMismatches kept;
    DisplayMismatches blended;
    uint32 betweenLines = 0;
    // 화면 모서리에는 지형과 벽의 선이 없다.
    const Vec3d background = at(Mode::Original, view, 0);
    const double through = 1.0 - TerrainDisplayFirstOpacity;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const Vec3d original = at(Mode::Original, view, pixel);
        for (const Mode mode : {Mode::SolidBase, Mode::MaskedBase, Mode::Cleared}) {
            if (!DisplayNear(at(mode, view, pixel), original)) {
                kept.Add(view, mode, pixel, size.x, at(mode, view, pixel), original);
            }
        }

        const Vec3d litOriginal = at(Mode::Original, 0, pixel);
        const Vec3d litFirst = at(Mode::FirstOverlay, 0, pixel);
        if (DisplayNear(litFirst, litOriginal, TerrainDisplayDifferentScale)) {
            continue;
        }

        const Vec3d actual = at(Mode::FirstOverlay, view, pixel);
        const Vec3d expected = original * through + (litFirst - litOriginal * through);
        const bool line = !DisplayNear(original, background);
        betweenLines += line ? 0u : 1u;
        // 선 픽셀의 깊이는 표면보다 조금 앞일 수 있어 덧그리기가 가려질 수 있다.
        if (!DisplayNear(actual, expected, 2.0) && !(line && DisplayNear(actual, original))) {
            blended.Add(view, Mode::FirstOverlay, pixel, size.x, actual, expected);
        }
    }

    printf("    scene TE %s pixels: between lines %u\n", TerrainDisplayViewNames[view],
           betweenLines);
    CheckDisplayPart(check, view, kept.count == 0, "keeps its lines when the base is replaced");
    CheckDisplayPart(check, view, blended.count == 0 && betweenLines >= TerrainDisplayMinPixels,
                     "draws the overlay over the terrain surface");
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
    // wireframe 선의 간격이 정해지도록 LOD 0으로 고정한다. 강제 LOD는 마지막 LOD와 같아야 하므로
    // 지형의 LOD를 하나만 둔다.
    desc.lastLodIndex = 0;
    desc.forcedLod = 0;
    desc.lodToMaterial = lodToMaterial.Slice(0, 1);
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
    // 장치에 wireframeFill이 없으면 그 view는 Lit로 그려져 앞의 editor view와 같다.
    if (wireframeFill) {
        CheckDisplayWireframeView(runs, check);
    }
}

} // namespace sandbox
