#include "MaterialSceneShadingModels.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>
#include <string.h>

// 장면 U(Docs/Design/Renderer 35.4절 RS11a — 간접광 배율·GI 방식 요청) 대조다.
namespace sandbox {

namespace {

// RGBA16Float 셋(세기 1·0.5·0)의 선형 대조 허용 오차(절대 + 상대 — half 반올림 셋)다.
constexpr double IndirectSceneAbsoluteTolerance = 2.0e-3;
constexpr double IndirectSceneRelativeTolerance = 4.0e-3;
// capture 몫이 바뀌었다고 보는 차(허용의 배수)와 그런 픽셀 하한(공허 방지)이다.
constexpr double IndirectSceneChangedScale = 4.0;
constexpr rocks::uint32 IndirectSceneMinChangedPixels = 256;
// GBuffer D를 받지 못하는 형식(OpenGL ES — 32.3절)의 Deferred view는 D 모델 큐브 넷을 그리지 않아
// DefaultLit 큐브 하나만 남는다 — 그 view의 하한이다.
constexpr rocks::uint32 IndirectSceneMinChangedPixelsWithoutCustomData = 128;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 IndirectScenePrintedMismatches = 4;

double IndirectSceneLargest(const rocks::Vec3d& value) noexcept {
    return rocks::math::Max(rocks::math::Abs(value.x),
                            rocks::math::Max(rocks::math::Abs(value.y), rocks::math::Abs(value.z)));
}

bool IndirectSceneSameBytes(const rocks::Array<rocks::uint8>& a,
                            const rocks::Array<rocks::uint8>& b) noexcept {
    return a.Size() == b.Size() && !a.IsEmpty() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 한 경로(장면 색 셋)의 선형 대조다.
void CheckIndirectLinear(const char* label, const char* path, const rocks::Array<rocks::uint8>& one,
                         const rocks::Array<rocks::uint8>& half,
                         const rocks::Array<rocks::uint8>& zero, rocks::usize pixelCount,
                         rocks::uint32 minimumChanged, ShadingModelSceneCheck check) noexcept {
    rocks::uint32 mismatches = 0;
    rocks::uint32 changed = 0;
    double largest = 0.0;
    for (rocks::usize pixel = 0; pixel < pixelCount; ++pixel) {
        const rocks::Vec3d full = ShadingModelColorAt(one, pixel);
        const rocks::Vec3d none = ShadingModelColorAt(zero, pixel);
        const rocks::Vec3d actual = ShadingModelColorAt(half, pixel);
        const rocks::Vec3d expected = (full + none) * 0.5;
        const double tolerance =
            IndirectSceneAbsoluteTolerance +
            IndirectSceneRelativeTolerance *
                rocks::math::Max(IndirectSceneLargest(full), IndirectSceneLargest(none));
        const double error = IndirectSceneLargest(actual - expected);
        largest = rocks::math::Max(largest, error);
        if (error > tolerance) {
            if (mismatches < IndirectScenePrintedMismatches) {
                printf("    %s scene U %s pixel %u: got (%.5f, %.5f, %.5f) expected (%.5f, %.5f, "
                       "%.5f)\n",
                       label, path, static_cast<unsigned>(pixel), actual.x, actual.y, actual.z,
                       expected.x, expected.y, expected.z);
            }

            ++mismatches;
        }

        if (IndirectSceneLargest(full - none) > IndirectSceneChangedScale * tolerance) {
            ++changed;
        }
    }

    printf(
        "    %s scene U %s indirect lighting intensity: changed %u, mismatches %u, largest %.6f\n",
        label, path, changed, mismatches, largest);
    check(mismatches == 0,
          "scene U reflection captures scale linearly with the indirect lighting intensity");
    check(changed >= minimumChanged,
          "scene U indirect lighting intensity changes the reflection capture contribution");
}

} // namespace

void CheckIndirectLightingScene(const char* label, const ShadingModelSceneReadback& one,
                                const ShadingModelSceneReadback& half,
                                const ShadingModelSceneReadback& zero,
                                ShadingModelSceneCheck check) noexcept {
    const rocks::usize pixelCount = static_cast<rocks::usize>(one.size.x) * one.size.y;
    const rocks::usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    const ShadingModelSceneReadback* runs[] = {&one, &half, &zero};
    bool ready = true;
    for (const ShadingModelSceneReadback* run : runs) {
        ready = ready && run->present && run->size == one.size &&
                run->indirectDeferred.Size() == colorBytes &&
                run->indirectForward.Size() == colorBytes;
    }

    check(ready, "scene U indirect frames read back");
    if (!ready) {
        return;
    }

    CheckIndirectLinear(label, "Deferred", one.indirectDeferred, half.indirectDeferred,
                        zero.indirectDeferred, pixelCount,
                        one.deferredCustomData ? IndirectSceneMinChangedPixels
                                               : IndirectSceneMinChangedPixelsWithoutCustomData,
                        check);
    CheckIndirectLinear(label, "Forward+", one.indirectForward, half.indirectForward,
                        zero.indirectForward, pixelCount, IndirectSceneMinChangedPixels, check);
}

void CheckIndirectLightingRequest(const char* label, const ShadingModelSceneReadback& none,
                                  const ShadingModelSceneReadback& requested,
                                  ShadingModelSceneCheck check) noexcept {
    const bool ready = none.present && requested.present;
    check(ready, "scene U global illumination request frames read back");
    if (!ready) {
        return;
    }

    // VoxelConeTracing(36.4a절 VC3b)은 결정된 방식이라 voxel AO가 sky·반사 capture 몫을 가린다.
    // 광선 추적 GI는 하늘의 확산빛을 대신한다. 간접광 프레임이 두 경로 모두 달라야 한다.
    if (requested.indirectGiResolved != rocks::render::DynamicGiMethod::None) {
        const bool changed =
            !IndirectSceneSameBytes(none.indirectDeferred, requested.indirectDeferred) &&
            !IndirectSceneSameBytes(none.indirectForward, requested.indirectForward);
        printf("    %s scene U global illumination request %u: indirect frames changed %s\n", label,
               static_cast<unsigned>(requested.indirectGiRequest), changed ? "yes" : "no");
        check(
            changed,
            "scene U the dynamic global illumination changes the indirect lighting of both paths");
        return;
    }

    const bool same = IndirectSceneSameBytes(none.directDeferred, requested.directDeferred) &&
                      IndirectSceneSameBytes(none.directForward, requested.directForward) &&
                      IndirectSceneSameBytes(none.shadowedDeferred, requested.shadowedDeferred) &&
                      IndirectSceneSameBytes(none.shadowedForward, requested.shadowedForward) &&
                      IndirectSceneSameBytes(none.indirectDeferred, requested.indirectDeferred) &&
                      IndirectSceneSameBytes(none.indirectForward, requested.indirectForward);
    printf("    %s scene U global illumination request %u: same as none %s\n", label,
           static_cast<unsigned>(requested.indirectGiRequest), same ? "yes" : "no");
    check(same, "scene U lowered global illumination requests render like no dynamic global "
                "illumination");
}

} // namespace sandbox
