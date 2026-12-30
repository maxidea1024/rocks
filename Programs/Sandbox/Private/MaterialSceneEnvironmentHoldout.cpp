#include "MaterialSceneEnvironmentHoldout.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <stdio.h>
#include <string.h>

// 장면 EH(Docs/Design/Renderer 46.6절 HO3 — 환경 holdout) 대조다.
namespace sandbox {

namespace {

// 색 허용(blend 식이 다른 두 판·CPU 곱 — 절대 + 상대, half 반올림 몇 번)과 alpha 1 허용이다.
constexpr double EnvironmentHoldoutAbsoluteTolerance = 2.0e-3;
constexpr double EnvironmentHoldoutRelativeTolerance = 4.0e-3;
constexpr double EnvironmentHoldoutOpaqueTolerance = 2.0e-3;
// coverage가 (0, 1) 안이라고 보는 여백이다.
constexpr double EnvironmentHoldoutCoverageMargin = 1.0e-3;
// 픽셀 수 하한(공허한 통과 방지)과, 안개 색이 빠졌다고 보는 차(절대 허용의 배수)다.
constexpr rocks::uint32 EnvironmentHoldoutMinPixels = 256;
constexpr double EnvironmentHoldoutVisibleScale = 4.0;
// RGBA16Float 픽셀 byte 수다.
constexpr rocks::usize EnvironmentHoldoutPixelBytes = 8;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 EnvironmentHoldoutPrinted = 4;

enum class PixelClass : rocks::uint8 {
    Edge,
    Cube,
    Sky
};

const char* const ViewNames[EnvironmentHoldoutSceneViewCount] = {"Forward+", "Deferred"};

double HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel,
              rocks::uint32 channel) noexcept {
    rocks::uint16 half = 0;
    const rocks::usize offset =
        pixel * EnvironmentHoldoutPixelBytes + channel * sizeof(rocks::uint16);
    rocks::platform::MemoryCopy(&half, bytes.Data() + offset, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

bool NearValue(double a, double b) noexcept {
    const double scale = rocks::math::Max(rocks::math::Abs(a), rocks::math::Abs(b));
    return rocks::math::Abs(a - b) <=
           EnvironmentHoldoutAbsoluteTolerance + EnvironmentHoldoutRelativeTolerance * scale;
}

// 두 픽셀 RGB가 허용 안이다(b는 배율 scale을 곱한다).
bool NearColor(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b,
               rocks::usize pixel, double scale) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (!NearValue(HalfAt(a, pixel, channel), HalfAt(b, pixel, channel) * scale)) {
            return false;
        }
    }

    return true;
}

double ColorSum(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return HalfAt(bytes, pixel, 0) + HalfAt(bytes, pixel, 1) + HalfAt(bytes, pixel, 2);
}

bool SamePixel(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b,
               rocks::usize pixel) noexcept {
    const rocks::usize offset = pixel * EnvironmentHoldoutPixelBytes;
    return memcmp(a.Data() + offset, b.Data() + offset, EnvironmentHoldoutPixelBytes) == 0;
}

// E0 알파로 나눈 픽셀 종류다: 자신과 이웃 8 픽셀이 모두 0이면 큐브, 모두 1이면 하늘이다.
PixelClass ClassOf(const EnvironmentHoldoutSceneReadback& base, rocks::uint32 view, rocks::int32 x,
                   rocks::int32 y) noexcept {
    bool cube = true;
    bool sky = true;
    for (rocks::int32 dy = -1; dy <= 1; ++dy) {
        for (rocks::int32 dx = -1; dx <= 1; ++dx) {
            const rocks::int32 nx = x + dx;
            const rocks::int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= base.size.x || ny >= base.size.y) {
                return PixelClass::Edge;
            }

            const double alpha =
                HalfAt(base.colors[view], static_cast<rocks::usize>(ny) * base.size.x + nx, 3);
            cube = cube && alpha == 0.0;
            sky = sky && alpha == 1.0;
        }
    }

    return cube ? PixelClass::Cube : sky ? PixelClass::Sky : PixelClass::Edge;
}

// 실패 수를 세고 처음 몇 개를 출력한다.
struct Mismatches {
    rocks::uint32 count = 0;

    void Add(const char* label, const char* view, const char* what, rocks::int32 x,
             rocks::int32 y) noexcept {
        if (count++ < EnvironmentHoldoutPrinted) {
            printf("[%s] scene EH %s: %s at (%d, %d)\n", label, view, what, x, y);
        }
    }
};

const EnvironmentHoldoutSceneReadback& Run(
    const EnvironmentHoldoutSceneReadback (&runs)[EnvironmentHoldoutSceneRunCount],
    EnvironmentHoldoutSceneMode mode) noexcept {
    return runs[EnvironmentHoldoutSceneModeIndex(mode)];
}

void CheckView(const char* label,
               const EnvironmentHoldoutSceneReadback (&runs)[EnvironmentHoldoutSceneRunCount],
               rocks::uint32 view, EnvironmentHoldoutSceneCheck check) noexcept {
    using Mode = EnvironmentHoldoutSceneMode;
    const char* name = ViewNames[view];
    const EnvironmentHoldoutSceneReadback& base = Run(runs, Mode::NoFog);
    const rocks::Array<rocks::uint8>& e0 = base.colors[view];
    const rocks::Array<rocks::uint8>& e1 = Run(runs, Mode::Fog).colors[view];
    const rocks::Array<rocks::uint8>& e2 = Run(runs, Mode::FogHoldout).colors[view];
    const rocks::Array<rocks::uint8>& e3 = Run(runs, Mode::FogPropagate).colors[view];
    const rocks::Array<rocks::uint8>& e4 = Run(runs, Mode::FogPropagateHoldout).colors[view];
    const rocks::Array<rocks::uint8>& e5 = Run(runs, Mode::FogPropagateUnsupported).colors[view];
    const rocks::Array<rocks::uint8>& a0 = Run(runs, Mode::Atmosphere).colors[view];
    const rocks::Array<rocks::uint8>& a1 = Run(runs, Mode::AtmosphereHoldout).colors[view];
    const rocks::Array<rocks::uint8>& a2 = Run(runs, Mode::AtmospherePropagate).colors[view];
    const rocks::Array<rocks::uint8>& a3 =
        Run(runs, Mode::AtmospherePropagateHoldout).colors[view];
    const rocks::usize bytes = e0.Size();
    const bool fogHoldoutNeedsPropagation = memcmp(e2.Data(), e1.Data(), bytes) == 0;
    const bool fogHoldoutNeedsSupport = memcmp(e5.Data(), e3.Data(), bytes) == 0;
    rocks::uint32 cubePixels = 0;
    rocks::uint32 skyPixels = 0;
    rocks::uint32 fogCovered = 0;
    rocks::uint32 fogRemoved = 0;
    rocks::uint32 skyColored = 0;
    Mismatches e3Wrong;
    Mismatches e4Wrong;
    Mismatches a1Wrong;
    Mismatches a2Wrong;
    Mismatches a3Wrong;
    for (rocks::int32 y = 0; y < base.size.y; ++y) {
        for (rocks::int32 x = 0; x < base.size.x; ++x) {
            const PixelClass kind = ClassOf(base, view, x, y);
            if (kind == PixelClass::Edge) {
                continue;
            }

            const rocks::usize pixel = static_cast<rocks::usize>(y) * base.size.x + x;
            if (kind == PixelClass::Cube) {
                ++cubePixels;
                // E3: 큐브 a 0, RGB는 E1과 허용 안이다.
                if (HalfAt(e3, pixel, 3) != 0.0 || !NearColor(e3, e1, pixel, 1.0)) {
                    e3Wrong.Add(label, name, "E3 cube pixel differs", x, y);
                }

                // E4: coverage가 (0, 1) 안이고 RGB = E0 × (1 − a)다.
                const double coverage = HalfAt(e4, pixel, 3);
                if (coverage <= EnvironmentHoldoutCoverageMargin ||
                    coverage >= 1.0 - EnvironmentHoldoutCoverageMargin ||
                    !NearColor(e4, e0, pixel, 1.0 - coverage)) {
                    e4Wrong.Add(label, name, "E4 cube pixel is not E0 x (1 - coverage)", x, y);
                }

                fogRemoved += ColorSum(e1, pixel) - ColorSum(e4, pixel) >
                                      EnvironmentHoldoutVisibleScale *
                                          EnvironmentHoldoutAbsoluteTolerance
                                  ? 1u
                                  : 0u;
                // A1: AP 0 — 이 거리에서 AP는 작아 허용 안이다.
                if (!NearColor(a1, a0, pixel, 1.0)) {
                    a1Wrong.Add(label, name, "A1 cube pixel differs from A0", x, y);
                }

                // A2: 큐브 a 0이다.
                if (HalfAt(a2, pixel, 3) != 0.0) {
                    a2Wrong.Add(label, name, "A2 cube alpha is not 0", x, y);
                }

                // A3: RGB = E0 × (1 − a)다.
                const double apCoverage = HalfAt(a3, pixel, 3);
                if (apCoverage < 0.0 || apCoverage >= 1.0 ||
                    !NearColor(a3, e0, pixel, 1.0 - apCoverage)) {
                    a3Wrong.Add(label, name, "A3 cube pixel is not E0 x (1 - coverage)", x, y);
                }

                continue;
            }

            ++skyPixels;
            // E3: 하늘 RGB는 E1과 허용 안이고, 안개가 하늘을 가려 a가 (0, 1) 안이다.
            if (!NearColor(e3, e1, pixel, 1.0)) {
                e3Wrong.Add(label, name, "E3 sky color differs from E1", x, y);
            }

            const double skyAlpha = HalfAt(e3, pixel, 3);
            fogCovered += skyAlpha > EnvironmentHoldoutCoverageMargin &&
                                  skyAlpha < 1.0 - EnvironmentHoldoutCoverageMargin
                              ? 1u
                              : 0u;
            // E4: 하늘 RGB 0, a 1이다(안개가 뚫린다).
            const double holdoutAlpha = HalfAt(e4, pixel, 3);
            if (ColorSum(e4, pixel) != 0.0 ||
                holdoutAlpha < 1.0 - EnvironmentHoldoutOpaqueTolerance ||
                holdoutAlpha > 1.0 + EnvironmentHoldoutOpaqueTolerance) {
                e4Wrong.Add(label, name, "E4 sky pixel is not (0, 0, 0, 1)", x, y);
            }

            // A1: 하늘 pass holdout은 전파가 필요하다(byte 같다).
            if (!SamePixel(a1, a0, pixel)) {
                a1Wrong.Add(label, name, "A1 sky pixel differs from A0", x, y);
            }

            // A2: 하늘은 완전 불투명(a 0)이고 하늘 색이 있다.
            if (HalfAt(a2, pixel, 3) != 0.0) {
                a2Wrong.Add(label, name, "A2 sky alpha is not 0", x, y);
            }

            skyColored += ColorSum(a2, pixel) > 0.0 ? 1u : 0u;
            // A3: 하늘 RGB 0, a 1이다(대기가 뚫린다).
            const double skyHoldoutAlpha = HalfAt(a3, pixel, 3);
            if (ColorSum(a3, pixel) != 0.0 ||
                skyHoldoutAlpha < 1.0 - EnvironmentHoldoutOpaqueTolerance ||
                skyHoldoutAlpha > 1.0 + EnvironmentHoldoutOpaqueTolerance) {
                a3Wrong.Add(label, name, "A3 sky pixel is not (0, 0, 0, 1)", x, y);
            }
        }
    }

    printf("[%s] scene EH %s: cube %u sky %u, E2=E1 %d, E5=E3 %d, fog covers sky %u, fog removed "
           "%u, sky colored %u, wrong E3 %u E4 %u A1 %u A2 %u A3 %u\n",
           label, name, cubePixels, skyPixels, fogHoldoutNeedsPropagation ? 1 : 0,
           fogHoldoutNeedsSupport ? 1 : 0, fogCovered, fogRemoved, skyColored, e3Wrong.count,
           e4Wrong.count, a1Wrong.count, a2Wrong.count, a3Wrong.count);
    check(cubePixels >= EnvironmentHoldoutMinPixels && skyPixels >= EnvironmentHoldoutMinPixels,
          "scene EH has 256+ cube and sky pixels");
    check(fogHoldoutNeedsPropagation,
          "scene EH fog holdout without propagation matches no holdout");
    check(fogHoldoutNeedsSupport,
          "scene EH fog holdout without renderer support matches propagation");
    check(e3Wrong.count == 0, "scene EH fog with propagation keeps the color and covers the sky");
    check(fogCovered >= EnvironmentHoldoutMinPixels, "scene EH fog alpha covers 256+ sky pixels");
    check(e4Wrong.count == 0, "scene EH fog holdout cuts the fog out of the scene");
    check(fogRemoved >= EnvironmentHoldoutMinPixels, "scene EH fog holdout removes visible fog");
    check(a1Wrong.count == 0, "scene EH atmosphere holdout without propagation keeps the sky");
    check(a2Wrong.count == 0, "scene EH atmosphere with propagation makes the sky opaque");
    check(skyColored >= EnvironmentHoldoutMinPixels, "scene EH atmosphere colors 256+ sky pixels");
    check(a3Wrong.count == 0, "scene EH atmosphere holdout cuts the sky out");
}

} // namespace

void CheckEnvironmentHoldoutScene(
    const char* label,
    const EnvironmentHoldoutSceneReadback (&runs)[EnvironmentHoldoutSceneRunCount],
    EnvironmentHoldoutSceneCheck check) noexcept {
    const EnvironmentHoldoutSceneReadback& base = runs[0];
    const rocks::usize bytes = static_cast<rocks::usize>(base.size.x) * base.size.y *
                               EnvironmentHoldoutPixelBytes;
    for (const EnvironmentHoldoutSceneReadback& run : runs) {
        bool sized = run.present && run.size == base.size;
        for (const rocks::Array<rocks::uint8>& color : run.colors) {
            sized = sized && color.Size() == bytes;
        }

        if (!sized) {
            printf("[%s] scene EH run %u is missing or has another size\n", label,
                   EnvironmentHoldoutSceneModeIndex(run.mode));
            check(false, "scene EH runs rendered at one size");
            return;
        }
    }

    for (rocks::uint32 view = 0; view < EnvironmentHoldoutSceneViewCount; ++view) {
        CheckView(label, runs, view, check);
    }
}

} // namespace sandbox
