#include "MaterialSceneShadingModels.h"

#include <stdio.h>
#include <string.h>

// 장면 G holdout 판(Docs/Design/Renderer 46.5절 HO2 — primitive alpha holdout) 대조다.
namespace sandbox {

namespace {

// RGBA16Float 픽셀 하나의 byte 수와 holdout 장면 색 (0, 0, 0, 1)의 half byte(1 = 0x3C00, little
// endian)다.
constexpr rocks::usize AlphaHoldoutPixelBytes = 8;
constexpr rocks::uint8 AlphaHoldoutColor[AlphaHoldoutPixelBytes] = {0, 0, 0, 0, 0, 0, 0x00, 0x3C};
// 안쪽 픽셀 하한과, 바깥 비교에서 빼는 holdout 큐브 둘레 폭(픽셀)이다.
constexpr rocks::uint32 AlphaHoldoutMinInteriorPixels = 256;
constexpr rocks::int32 AlphaHoldoutMargin = 2;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 AlphaHoldoutPrintedMismatches = 4;

bool HoldoutInterior(const ShadingModelSceneReadback& run, rocks::usize pixel) noexcept {
    const rocks::uint32 id = run.pixels[pixel].id;
    return id != ShadingModelSceneMiss && id / 8 == ShadingModelCubeDefaultLit;
}

bool NearHoldout(const ShadingModelSceneReadback& run, rocks::int32 x, rocks::int32 y) noexcept {
    for (rocks::int32 dy = -AlphaHoldoutMargin; dy <= AlphaHoldoutMargin; ++dy) {
        for (rocks::int32 dx = -AlphaHoldoutMargin; dx <= AlphaHoldoutMargin; ++dx) {
            const rocks::int32 nx = x + dx;
            const rocks::int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= run.size.x || ny >= run.size.y) {
                continue;
            }

            const rocks::usize pixel = static_cast<rocks::usize>(ny) * run.size.x + nx;
            if (HoldoutInterior(run, pixel)) {
                return true;
            }
        }
    }

    return false;
}

bool SamePixel(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b,
               rocks::usize pixel) noexcept {
    const rocks::usize offset = pixel * AlphaHoldoutPixelBytes;
    return memcmp(a.Data() + offset, b.Data() + offset, AlphaHoldoutPixelBytes) == 0;
}

bool IsHoldoutColor(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return memcmp(bytes.Data() + pixel * AlphaHoldoutPixelBytes, AlphaHoldoutColor,
                  AlphaHoldoutPixelBytes) == 0;
}

// 장면 색 하나(한 프레임·한 경로)의 세 판을 대조한다.
void CheckAlphaHoldoutTarget(const char* label, const char* target,
                             const ShadingModelSceneReadback& holdout,
                             const rocks::Array<rocks::uint8>& on,
                             const rocks::Array<rocks::uint8>& off,
                             const rocks::Array<rocks::uint8>& supportOff,
                             ShadingModelSceneCheck check) noexcept {
    const rocks::usize pixelCount = static_cast<rocks::usize>(holdout.size.x) * holdout.size.y;
    const rocks::usize bytes = pixelCount * AlphaHoldoutPixelBytes;
    if (on.Size() != bytes || off.Size() != bytes || supportOff.Size() != bytes ||
        holdout.pixels.Size() != pixelCount) {
        printf("[%s] scene G holdout %s: readback sizes %llu %llu %llu (pixels %llu), expected "
               "%llu\n",
               label, target, static_cast<unsigned long long>(on.Size()),
               static_cast<unsigned long long>(off.Size()),
               static_cast<unsigned long long>(supportOff.Size()),
               static_cast<unsigned long long>(holdout.pixels.Size()),
               static_cast<unsigned long long>(bytes));
        check(false, "scene G holdout readbacks have the scene color size");
        return;
    }

    const bool supportOffSame = memcmp(supportOff.Data(), off.Data(), bytes) == 0;
    rocks::uint32 interior = 0;
    rocks::uint32 interiorWrong = 0;
    rocks::uint32 interiorHoldoutWhenOff = 0;
    rocks::uint32 outsideChanged = 0;
    rocks::uint32 printed = 0;
    for (rocks::int32 y = 0; y < holdout.size.y; ++y) {
        for (rocks::int32 x = 0; x < holdout.size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * holdout.size.x + x;
            if (HoldoutInterior(holdout, pixel)) {
                ++interior;
                interiorHoldoutWhenOff += IsHoldoutColor(off, pixel) ? 1u : 0u;
                if (!IsHoldoutColor(on, pixel)) {
                    ++interiorWrong;
                    if (printed++ < AlphaHoldoutPrintedMismatches) {
                        printf("[%s] scene G holdout %s: interior pixel (%d, %d) is not (0, 0, 0, "
                               "1)\n",
                               label, target, x, y);
                    }
                }

                continue;
            }

            if (!NearHoldout(holdout, x, y) && !SamePixel(on, off, pixel)) {
                ++outsideChanged;
                if (printed++ < AlphaHoldoutPrintedMismatches) {
                    printf("[%s] scene G holdout %s: pixel (%d, %d) away from the holdout cube "
                           "changed\n",
                           label, target, x, y);
                }
            }
        }
    }

    printf("[%s] scene G holdout %s: interior %u (wrong %u, holdout color without propagation "
           "%u), outside changed %u, support off same %d\n",
           label, target, interior, interiorWrong, interiorHoldoutWhenOff, outsideChanged,
           supportOffSame ? 1 : 0);
    check(supportOffSame, "scene G holdout without renderer support matches no propagation");
    check(interior >= AlphaHoldoutMinInteriorPixels, "scene G holdout cube covers 256+ pixels");
    check(interiorWrong == 0, "scene G holdout cube pixels are (0, 0, 0, 1)");
    check(interiorHoldoutWhenOff == 0, "scene G holdout cube is shaded without propagation");
    check(outsideChanged == 0, "scene G holdout leaves pixels away from the cube unchanged");
}

} // namespace

void CheckAlphaHoldoutScene(const char* label, const ShadingModelSceneReadback& holdout,
                            const ShadingModelSceneReadback& propagateOff,
                            const ShadingModelSceneReadback& supportOff,
                            ShadingModelSceneCheck check) noexcept {
    if (!holdout.present || !propagateOff.present || !supportOff.present) {
        check(false, "scene G holdout runs rendered");
        return;
    }

    CheckAlphaHoldoutTarget(label, "direct Forward+", holdout, holdout.directForward,
                            propagateOff.directForward, supportOff.directForward, check);
    CheckAlphaHoldoutTarget(label, "direct Deferred", holdout, holdout.directDeferred,
                            propagateOff.directDeferred, supportOff.directDeferred, check);
    CheckAlphaHoldoutTarget(label, "shadowed Forward+", holdout, holdout.shadowedForward,
                            propagateOff.shadowedForward, supportOff.shadowedForward, check);
    CheckAlphaHoldoutTarget(label, "shadowed Deferred", holdout, holdout.shadowedDeferred,
                            propagateOff.shadowedDeferred, supportOff.shadowedDeferred, check);
}

} // namespace sandbox
