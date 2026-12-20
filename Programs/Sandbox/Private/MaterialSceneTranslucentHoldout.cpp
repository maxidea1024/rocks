#include "MaterialSceneTranslucentHoldout.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <stdio.h>
#include <string.h>

// 장면 TH(Docs/Design/Renderer 46.7절 HO4 — 반투명 holdout, 46.8절 HO5 — 굴절·AfterDOF·물) 대조다.
namespace sandbox {

namespace {

// 색·alpha 허용(blend 식이 다른 판·CPU 곱 — 절대 + 상대, half 반올림 몇 번)이다.
constexpr double TranslucentHoldoutAbsoluteTolerance = 2.0e-3;
constexpr double TranslucentHoldoutRelativeTolerance = 4.0e-3;
// 반투명이 덮었다고 보는 RGB 차(절대 허용의 배수)다.
constexpr double TranslucentHoldoutCoveredScale = 4.0;
// 분류마다 픽셀 수 하한(공허한 통과 방지)이다.
constexpr rocks::uint32 TranslucentHoldoutMinPixels = 256;
// RGBA16Float 픽셀 byte 수다.
constexpr rocks::usize TranslucentHoldoutPixelBytes = 8;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 TranslucentHoldoutPrinted = 4;

enum class PixelClass : rocks::uint8 {
    Edge,
    Cube,
    Sky,
    CoveredCube,
    CoveredSky,
    Count
};

constexpr rocks::uint32 PixelClassCount = static_cast<rocks::uint32>(PixelClass::Count);

const char* const ViewNames[TranslucentHoldoutSceneViewCount] = {"Forward+", "Deferred"};

double HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel,
              rocks::uint32 channel) noexcept {
    rocks::uint16 half = 0;
    const rocks::usize offset =
        pixel * TranslucentHoldoutPixelBytes + channel * sizeof(rocks::uint16);
    rocks::platform::MemoryCopy(&half, bytes.Data() + offset, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

bool NearValue(double a, double b) noexcept {
    const double scale = rocks::math::Max(rocks::math::Abs(a), rocks::math::Abs(b));
    return rocks::math::Abs(a - b) <=
           TranslucentHoldoutAbsoluteTolerance + TranslucentHoldoutRelativeTolerance * scale;
}

// 픽셀 RGB가 기준 RGB × scale과 허용 안이다.
bool NearColor(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b,
               rocks::usize pixel, double scale) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (!NearValue(HalfAt(a, pixel, channel), HalfAt(b, pixel, channel) * scale)) {
            return false;
        }
    }

    return true;
}

// 두 픽셀 RGBA가 허용 안이다.
bool NearPixel(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b,
               rocks::usize pixel) noexcept {
    for (rocks::uint32 channel = 0; channel < 4; ++channel) {
        if (!NearValue(HalfAt(a, pixel, channel), HalfAt(b, pixel, channel))) {
            return false;
        }
    }

    return true;
}

// 픽셀 하나의 분류(이웃을 보지 않은 값)다: R0 알파(0 큐브·1 하늘)와 T0 RGB 차.
PixelClass RawClassOf(const rocks::Array<rocks::uint8>& r0, const rocks::Array<rocks::uint8>& t0,
                      rocks::usize pixel) noexcept {
    const double alpha = HalfAt(r0, pixel, 3);
    double difference = 0.0;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        difference = rocks::math::Max(
            difference, rocks::math::Abs(HalfAt(t0, pixel, channel) - HalfAt(r0, pixel, channel)));
    }

    const bool covered =
        difference > TranslucentHoldoutAbsoluteTolerance * TranslucentHoldoutCoveredScale;
    if (alpha == 0.0) {
        return covered ? PixelClass::CoveredCube : PixelClass::Cube;
    }

    if (alpha == 1.0) {
        return covered ? PixelClass::CoveredSky : PixelClass::Sky;
    }

    return PixelClass::Edge;
}

// 자신과 이웃 8 픽셀이 같은 분류면 그 분류, 아니면 Edge다.
PixelClass ClassOf(const rocks::Array<rocks::uint8>& r0, const rocks::Array<rocks::uint8>& t0,
                   rocks::IntVec2 size, rocks::int32 x, rocks::int32 y) noexcept {
    const PixelClass center =
        RawClassOf(r0, t0, static_cast<rocks::usize>(y) * size.x + static_cast<rocks::usize>(x));
    for (rocks::int32 dy = -1; dy <= 1; ++dy) {
        for (rocks::int32 dx = -1; dx <= 1; ++dx) {
            const rocks::int32 nx = x + dx;
            const rocks::int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= size.x || ny >= size.y ||
                RawClassOf(r0, t0, static_cast<rocks::usize>(ny) * size.x + nx) != center) {
                return PixelClass::Edge;
            }
        }
    }

    return center;
}

// 실패 수를 세고 처음 몇 개를 출력한다.
struct Mismatches {
    rocks::uint32 count = 0;

    void Add(const char* label, const char* view, const char* what, rocks::int32 x,
             rocks::int32 y) noexcept {
        if (count++ < TranslucentHoldoutPrinted) {
            printf("[%s] scene TH %s: %s at (%d, %d)\n", label, view, what, x, y);
        }
    }
};

const rocks::Array<rocks::uint8>&
ColorsOf(const TranslucentHoldoutSceneReadback (&runs)[TranslucentHoldoutSceneRunCount],
         TranslucentHoldoutSceneMode mode, rocks::uint32 view) noexcept {
    return runs[TranslucentHoldoutSceneModeIndex(mode)].colors[view];
}

void CheckView(const char* label,
               const TranslucentHoldoutSceneReadback (&runs)[TranslucentHoldoutSceneRunCount],
               rocks::uint32 view, TranslucentHoldoutSceneCheck check) noexcept {
    using Mode = TranslucentHoldoutSceneMode;
    const char* name = ViewNames[view];
    const rocks::IntVec2 size = runs[0].size;
    const rocks::Array<rocks::uint8>& r0 = ColorsOf(runs, Mode::Opaque, view);
    const rocks::Array<rocks::uint8>& t0 = ColorsOf(runs, Mode::Translucent, view);
    const rocks::Array<rocks::uint8>& t1 = ColorsOf(runs, Mode::TranslucentHoldout, view);
    const rocks::Array<rocks::uint8>& t2 = ColorsOf(runs, Mode::AlphaHoldoutBlend, view);
    const rocks::Array<rocks::uint8>& t3 = ColorsOf(runs, Mode::AlphaHoldoutBlendUnsupported, view);
    const rocks::Array<rocks::uint8>& t4 =
        ColorsOf(runs, Mode::TranslucentHoldoutUnsupported, view);
    const rocks::Array<rocks::uint8>& t5 = ColorsOf(runs, Mode::RefractionHoldout, view);
    const rocks::Array<rocks::uint8>& t6 = ColorsOf(runs, Mode::AfterDofHoldout, view);
    const rocks::Array<rocks::uint8>& w0 = ColorsOf(runs, Mode::WaterHoldout, view);
    const bool holdoutNeedsSupport = memcmp(t4.Data(), t0.Data(), t0.Size()) == 0;
    // T4가 T0과 다르면 다른 픽셀 수와 첫 픽셀 값을 남긴다(실패 문구용).
    if (!holdoutNeedsSupport && t4.Size() == t0.Size()) {
        rocks::uint32 differs = 0;
        rocks::usize first = 0;
        const rocks::usize pixelCount = t0.Size() / TranslucentHoldoutPixelBytes;
        for (rocks::usize pixel = 0; pixel < pixelCount; ++pixel) {
            const rocks::usize at = pixel * TranslucentHoldoutPixelBytes;
            if (memcmp(t4.Data() + at, t0.Data() + at, TranslucentHoldoutPixelBytes) != 0 &&
                differs++ == 0) {
                first = pixel;
            }
        }

        printf("    scene TH %s: T4 differs from T0 at %u pixels, first (%d, %d) T4 (%.5f, %.5f, "
               "%.5f, %.5f) T0 (%.5f, %.5f, %.5f, %.5f)\n",
               name, differs, static_cast<int>(first % static_cast<rocks::usize>(size.x)),
               static_cast<int>(first / static_cast<rocks::usize>(size.x)), HalfAt(t4, first, 0),
               HalfAt(t4, first, 1), HalfAt(t4, first, 2), HalfAt(t4, first, 3),
               HalfAt(t0, first, 0), HalfAt(t0, first, 1), HalfAt(t0, first, 2),
               HalfAt(t0, first, 3));
    }

    const double opacity = TranslucentHoldoutSceneOpacity;
    rocks::uint32 counts[PixelClassCount] = {};
    Mismatches t0Wrong;
    Mismatches t1Wrong;
    Mismatches t2Wrong;
    Mismatches t3Wrong;
    Mismatches t5Wrong;
    Mismatches t6Wrong;
    Mismatches w0Wrong;
    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const PixelClass kind = ClassOf(r0, t0, size, x, y);
            ++counts[static_cast<rocks::uint32>(kind)];
            if (kind == PixelClass::Edge) {
                continue;
            }

            const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
            // T0: 반투명이 a를 바꾼다(하늘 1 − opacity, 큐브 0).
            if (kind == PixelClass::CoveredSky && !NearValue(HalfAt(t0, pixel, 3), 1.0 - opacity)) {
                t0Wrong.Add(label, name, "translucent alpha over the sky", x, y);
            }

            if (kind == PixelClass::CoveredCube && HalfAt(t0, pixel, 3) != 0.0) {
                t0Wrong.Add(label, name, "translucent alpha over the cube", x, y);
            }

            // T1: 덮은 하늘은 RGB 0·a 1, 덮은 큐브는 RGB = R0 × (1 − opacity)·a opacity, 나머지는
            // R0이다.
            bool t1Good = true;
            if (kind == PixelClass::CoveredSky) {
                t1Good = NearColor(t1, r0, pixel, 0.0) && NearValue(HalfAt(t1, pixel, 3), 1.0);
            } else if (kind == PixelClass::CoveredCube) {
                t1Good = NearColor(t1, r0, pixel, 1.0 - opacity) &&
                         NearValue(HalfAt(t1, pixel, 3), opacity);
            } else {
                t1Good = NearPixel(t1, r0, pixel);
            }

            if (!t1Good) {
                t1Wrong.Add(label, name, "instance holdout", x, y);
            }

            // T2·T3: AlphaHoldout 블렌드는 지원과 무관하게 T1과 같다.
            if (!NearPixel(t2, t1, pixel)) {
                t2Wrong.Add(label, name, "AlphaHoldout blend", x, y);
            }

            if (!NearPixel(t3, t1, pixel)) {
                t3Wrong.Add(label, name, "AlphaHoldout blend without support", x, y);
            }

            // T5: IOR 굴절 holdout은 덮은 픽셀을 다 뚫는다(RGB 0·a 1 — IOR 덮개 1, 굴절 합성이
            // alpha를 둔다). 덮지 않은 픽셀은 R0이다.
            const bool covered = kind == PixelClass::CoveredCube || kind == PixelClass::CoveredSky;
            const bool t5Good =
                covered ? NearColor(t5, r0, pixel, 0.0) && NearValue(HalfAt(t5, pixel, 3), 1.0)
                        : NearPixel(t5, r0, pixel);
            if (!t5Good) {
                t5Wrong.Add(label, name, "refraction holdout", x, y);
            }

            // T6: AfterDOF holdout은 T1과 같다(분리 합성이 alpha를 통과시킨다).
            if (!NearPixel(t6, t1, pixel)) {
                t6Wrong.Add(label, name, "After DOF holdout", x, y);
            }

            // W0: 물 holdout은 큐브 픽셀이 RGB 0·a 1이고 하늘 픽셀은 R0이다.
            const bool cube = kind == PixelClass::Cube || kind == PixelClass::CoveredCube;
            const bool w0Good =
                cube ? NearColor(w0, r0, pixel, 0.0) && NearValue(HalfAt(w0, pixel, 3), 1.0)
                     : NearPixel(w0, r0, pixel);
            if (!w0Good) {
                w0Wrong.Add(label, name, "water holdout", x, y);
            }
        }
    }

    char message[160];
    snprintf(message, sizeof(message),
             "scene TH %s pixels cube %u sky %u covered cube %u covered sky %u (256+ each)", name,
             counts[static_cast<rocks::uint32>(PixelClass::Cube)],
             counts[static_cast<rocks::uint32>(PixelClass::Sky)],
             counts[static_cast<rocks::uint32>(PixelClass::CoveredCube)],
             counts[static_cast<rocks::uint32>(PixelClass::CoveredSky)]);
    bool enough = true;
    for (rocks::uint32 kind = 1; kind < PixelClassCount; ++kind) {
        enough = enough && counts[kind] >= TranslucentHoldoutMinPixels;
    }

    check(enough, message);
    check(t0Wrong.count == 0, "scene TH plain translucency changes the scene alpha");
    check(t1Wrong.count == 0,
          "scene TH instance holdout removes the translucent color and holds out its coverage");
    check(t2Wrong.count == 0, "scene TH AlphaHoldout blend matches the instance holdout");
    check(t3Wrong.count == 0,
          "scene TH AlphaHoldout blend without renderer support matches the instance holdout");
    check(holdoutNeedsSupport,
          "scene TH instance holdout without renderer support matches plain translucency");
    check(t5Wrong.count == 0,
          "scene TH refraction (IOR) holdout covers fully and refraction keeps the alpha");
    check(t6Wrong.count == 0,
          "scene TH After DOF holdout matches the instance holdout (alpha passthrough)");
    check(w0Wrong.count == 0, "scene TH water holdout punches the water cube out");
}

} // namespace

void CheckTranslucentHoldoutScene(
    const char* label,
    const TranslucentHoldoutSceneReadback (&runs)[TranslucentHoldoutSceneRunCount],
    TranslucentHoldoutSceneCheck check) noexcept {
    bool present = true;
    for (const TranslucentHoldoutSceneReadback& run : runs) {
        const rocks::usize bytes =
            static_cast<rocks::usize>(run.size.x) * run.size.y * TranslucentHoldoutPixelBytes;
        present = present && run.present && run.size == runs[0].size;
        for (const rocks::Array<rocks::uint8>& colors : run.colors) {
            present = present && colors.Size() == bytes;
        }
    }

    check(present, "scene TH reads back every run");
    if (!present) {
        return;
    }

    for (rocks::uint32 view = 0; view < TranslucentHoldoutSceneViewCount; ++view) {
        CheckView(label, runs, view, check);
    }
}

} // namespace sandbox
