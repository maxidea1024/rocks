#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeightFog.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <stdio.h>
#include <string.h>

// 장면 CL capture(Docs/Design/Renderer 44.5f절 VC6c2) 대조다. 반사 capture face view는 구름을 전체
// 해상도·jitter 0.5·반사 표본 수로 장면 색에 바로 추적한다(배경 하늘 0 — face rgb = 구름 휘도).
// 대조는 렌더러가 시험 readback으로 export한 face 장면 색 cube(필터 전 mip 0)의 위를 보는 face를 그
// face view 광선의 CPU 층 참조와 견준다.
namespace sandbox {

namespace {

// face 텍셀 격자(시작·간격 — 128 크기에 16 × 16)와 경계 jitter, 허용(장면 CL Mode 1 격자 대조와
// 같다)이다.
constexpr rocks::int32 CaptureGridStart = 4;
constexpr rocks::int32 CaptureGridStep = 8;
constexpr double CaptureJitter = 0.5;
constexpr double CaptureBoundaryJitter = 0.01;
constexpr double CaptureRelative = 0.02;
constexpr double CaptureAbsolute = 2.0e-3;
// 최소 대조 수(격자 256에서 상자 둘레 텍셀을 뺀 값보다 작게)와 층 경계 비율 상한이다.
constexpr rocks::uint32 CaptureMinCompared = 150;
constexpr double CaptureMaxBoundaryRatio = 0.02;
// 안개 대조 허용(구름 투과율의 CPU 허용이 하늘 안개 배경에 곱해진다)과 안개가 휘도를 분명히 바꾼
// 텍셀의 비율·최소 수다.
constexpr double CaptureFogRelative = 0.05;
constexpr double CaptureFogEffect = 0.05;
constexpr rocks::uint32 CaptureFogMinEffective = 20;
// 맵 공간 run에서 capture 맵 기준점과 주 view 맵 기준점이 떨어져야 하는 거리(cm — 카메라 사이 30
// km의 1/3)와 CPU 맵 공간과의 허용(cm)이다.
constexpr double CaptureShadowApartCm = 1000000.0;
constexpr double CaptureShadowAnchorToleranceCm = 1.0e-3;
// 구름 없는 sky light capture 위 face 평균 휘도 상한(대기 없음 — 0)이다.
constexpr double CaptureSkyClearMax = 1.0e-6;
constexpr double CaptureNearDeviceDepth = 1.0;
constexpr double CaptureKmToCm = 100000.0;
// 실시간 capture 아래 반구 단색 허용(half 반올림 — 상대)이다(44.5f절 VC6d1).
constexpr double RealTimeLowerRelative = 2.0e-3;

double CaptureHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// cube readback(RGBA16Float, face 우선 여섯 면)을 읽었는가다.
bool CaptureFacesRead(const VolumetricCloudSceneReadback& run) noexcept {
    const rocks::usize size = run.captureSize;
    return run.present && size != 0 &&
           run.captureFaces.Size() == VolumetricCloudCaptureFaceCount * size * size * 8;
}

// face 텍셀 rgb다.
rocks::Vec3d CaptureTexel(const VolumetricCloudSceneReadback& run, rocks::uint32 face,
                          rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize size = run.captureSize;
    const rocks::usize texel = (face * size + static_cast<rocks::usize>(y)) * size + x;
    return rocks::Vec3d(CaptureHalf(run.captureFaces, texel * 4),
                        CaptureHalf(run.captureFaces, texel * 4 + 1),
                        CaptureHalf(run.captureFaces, texel * 4 + 2));
}

bool CaptureSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() && !left.IsEmpty() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

// face view 픽셀 위치의 광선이다(셰이더와 같다 — 근평면 점).
rocks::Vec3d CaptureRay(const rocks::render::RenderView& view, double pixelX,
                        double pixelY) noexcept {
    const double ndcX = pixelX / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - pixelY / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, CaptureNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 픽셀 네 모서리 광선 가운데 하나라도 가림 상자에 닿는가다(capture 위치가 원점이다 — 래스터 경계
// 텍셀을 뺀다).
bool CaptureNearBox(const rocks::render::RenderView& view, rocks::int32 x,
                    rocks::int32 y) noexcept {
    for (rocks::int32 corner = 0; corner < 4; ++corner) {
        if (VolumetricCloudSceneRayHitsBox(CaptureRay(view, static_cast<double>(x + corner % 2),
                                                      static_cast<double>(y + corner / 2)))) {
            return true;
        }
    }

    return false;
}

bool CaptureNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected,
                 double relative) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            CaptureAbsolute + relative * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

// CPU 참조의 face 값이다. fog가 있으면 추적 안 안개(44.5f절 VC6b 식 — 노출 1, 앞 깊이 tAP 점의 안개
// F: F × (1 − T) + F.a × L)와 구름 뒤 fog pass 하늘 안개(하늘 거리 fogDistances.y — 배경 0 위)를
// 얹는다.
rocks::Vec3d CaptureExpected(const rocks::render::VolumetricCloudLayerReferenceResult& reference,
                             const rocks::Vec3d& direction,
                             const rocks::render::HeightFogConstants* fog) noexcept {
    const rocks::Vec3d cloud(reference.color.x, reference.color.y, reference.color.z);
    if (fog == nullptr) {
        return cloud;
    }

    const double transmittance = reference.color.w;
    const rocks::render::HeightFogSample front = rocks::render::EvaluateHeightFog(
        *fog, direction * (reference.depthKm.x * CaptureKmToCm), rocks::Vec3d());
    const rocks::render::HeightFogSample sky = rocks::render::EvaluateHeightFog(
        *fog, direction * static_cast<double>(fog->fogDistances.y), rocks::Vec3d());
    return front.color * (1.0 - transmittance) + cloud * front.transmittance +
           sky.color * transmittance;
}

struct CaptureFaceResult {
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    rocks::uint32 mismatches = 0;
    // 안개가 휘도를 분명히 바꾼 텍셀 수다(안개 대조만 센다).
    rocks::uint32 effective = 0;
    double lowest = 1.0e30;
    double highest = 0.0;
};

// run의 capture face view다. 읽지 못한 run(배열이 비었다)은 빈 view(renderSize 0)를 돌려주어
// 대조가 실패로 끝난다.
const rocks::render::RenderView& CaptureViewOf(const VolumetricCloudSceneReadback& run,
                                               rocks::uint32 face) noexcept {
    static const rocks::render::RenderView missing{};
    return face < run.captureViews.Size() ? run.captureViews[face] : missing;
}

// 위를 보는 face의 격자 텍셀(상자 둘레 제외)을 CPU 참조와 견준다. jitter 0.5에서 맞지 않으면 ±
// 0.01에서도 보고, 그래도 맞지 않는데 세 참조의 투과율이 서로 다르면(표본 하나가 층 경계) 층
// 경계로 센다.
CaptureFaceResult CaptureCompareFace(const char* label, const VolumetricCloudSceneReadback& run,
                                     const rocks::render::HeightFogConstants* fog) noexcept {
    CaptureFaceResult result;
    const rocks::render::RenderView& view = CaptureViewOf(run, VolumetricCloudCaptureUpFace);
    if (!CaptureFacesRead(run) || view.renderSize.x != static_cast<rocks::int32>(run.captureSize)) {
        result.mismatches = 1;
        printf("    scene CL %s: capture faces were not read back (size %u, view %d)\n", label,
               run.captureSize, view.renderSize.x);
        return result;
    }

    const double relative = fog != nullptr ? CaptureFogRelative : CaptureRelative;
    const double offsets[] = {0.0, -CaptureBoundaryJitter, CaptureBoundaryJitter};
    const rocks::int32 size = static_cast<rocks::int32>(run.captureSize);
    for (rocks::int32 y = CaptureGridStart; y < size; y += CaptureGridStep) {
        for (rocks::int32 x = CaptureGridStart; x < size; x += CaptureGridStep) {
            if (CaptureNearBox(view, x, y)) {
                continue;
            }

            const rocks::Vec3d direction = CaptureRay(view, x + 0.5, y + 0.5);
            const rocks::Vec3d actual = CaptureTexel(run, VolumetricCloudCaptureUpFace, x, y);
            bool matched = false;
            bool boundary = false;
            rocks::Vec3d expected;
            double baseTransmittance = 1.0;
            for (rocks::uint32 index = 0; !matched && index < 3; ++index) {
                const rocks::render::VolumetricCloudLayerReferenceResult reference =
                    VolumetricCloudSceneCaptureReference(run.mode, view.cameraLocation, direction,
                                                         CaptureJitter + offsets[index]);
                const rocks::Vec3d candidate = CaptureExpected(reference, direction, fog);
                if (index == 0) {
                    expected = candidate;
                    baseTransmittance = reference.color.w;
                    if (fog != nullptr) {
                        const rocks::Vec3d plain = CaptureExpected(reference, direction, nullptr);
                        result.effective +=
                            CaptureNear(candidate, plain, CaptureFogEffect) ? 0u : 1u;
                    }
                }

                matched = CaptureNear(actual, candidate, relative);
                boundary = boundary ||
                           !CaptureNear(rocks::Vec3d(reference.color.w, 0.0, 0.0),
                                        rocks::Vec3d(baseTransmittance, 0.0, 0.0), CaptureRelative);
            }

            if (matched) {
                ++result.compared;
                result.lowest = rocks::math::Min(result.lowest, expected.x);
                result.highest = rocks::math::Max(result.highest, expected.x);
            } else if (boundary) {
                ++result.boundary;
            } else {
                if (result.mismatches == 0) {
                    printf("    scene CL %s texel (%d, %d): (%.5f, %.5f, %.5f) expected (%.5f, "
                           "%.5f, %.5f)\n",
                           label, x, y, actual.x, actual.y, actual.z, expected.x, expected.y,
                           expected.z);
                }

                ++result.mismatches;
                ++result.compared;
            }
        }
    }

    printf("    scene CL %s up face: %u texels compared (%u boundary, %u mismatches), red "
           "%.4f..%.4f\n",
           label, result.compared, result.boundary, result.mismatches, result.lowest,
           result.highest);
    return result;
}

bool CaptureFacePasses(const CaptureFaceResult& result) noexcept {
    const double boundaryLimit =
        rocks::math::Max(1.0, static_cast<double>(result.compared) * CaptureMaxBoundaryRatio);
    return result.mismatches == 0 && result.compared >= CaptureMinCompared &&
           static_cast<double>(result.boundary) <= boundaryLimit;
}

// face 하나의 평균 rgb 합이다.
double CaptureFaceMean(const VolumetricCloudSceneReadback& run, rocks::uint32 face) noexcept {
    const rocks::int32 size = static_cast<rocks::int32>(run.captureSize);
    double sum = 0.0;
    for (rocks::int32 y = 0; y < size; ++y) {
        for (rocks::int32 x = 0; x < size; ++x) {
            const rocks::Vec3d texel = CaptureTexel(run, face, x, y);
            sum += texel.x + texel.y + texel.z;
        }
    }

    return size > 0 ? sum / (static_cast<double>(size) * size) : 0.0;
}

// 실시간 capture 저해상도 face view 텍셀 (i, j) 중심 광선의 CPU 참조(rgb × capture 노출, 투과율)다
// (44.5f절 VC6d1).
rocks::Vec4d RealTimeReference(const VolumetricCloudSceneReadback& run,
                               const rocks::render::RenderView& view, rocks::int32 i,
                               rocks::int32 j, double jitter) noexcept {
    const rocks::Vec3d direction = CaptureRay(view, i + 0.5, j + 0.5);
    const rocks::render::VolumetricCloudLayerReferenceResult reference =
        VolumetricCloudSceneCaptureReference(run.mode, view.cameraLocation, direction, jitter);
    const double exposure = static_cast<double>(run.captureExposure);
    return rocks::Vec4d(reference.color.x * exposure, reference.color.y * exposure,
                        reference.color.z * exposure, reference.color.w);
}

// 합성 PS의 bilinear(clamp)처럼 저해상도 참조 넷을 섞는다(cube 텍셀 (x, y) — uv = (x + 0.5) ÷
// cube 크기, 저해상도 좌표 uv × 저해상도 크기 − 0.5).
rocks::Vec4d RealTimeBilinear(const VolumetricCloudSceneReadback& run,
                              const rocks::render::RenderView& view, rocks::int32 x, rocks::int32 y,
                              double jitter) noexcept {
    const rocks::int32 low = view.renderSize.x;
    const double scale = static_cast<double>(low) / static_cast<double>(run.captureSize);
    const double u = (x + 0.5) * scale - 0.5;
    const double v = (y + 0.5) * scale - 0.5;
    const rocks::int32 i0 = static_cast<rocks::int32>(rocks::math::Floor(u));
    const rocks::int32 j0 = static_cast<rocks::int32>(rocks::math::Floor(v));
    const double fx = u - i0;
    const double fy = v - j0;
    const auto clampIndex = [low](rocks::int32 index) noexcept {
        return rocks::math::Clamp(index, 0, low - 1);
    };
    const rocks::Vec4d a = RealTimeReference(run, view, clampIndex(i0), clampIndex(j0), jitter);
    const rocks::Vec4d b = RealTimeReference(run, view, clampIndex(i0 + 1), clampIndex(j0), jitter);
    const rocks::Vec4d c = RealTimeReference(run, view, clampIndex(i0), clampIndex(j0 + 1), jitter);
    const rocks::Vec4d d =
        RealTimeReference(run, view, clampIndex(i0 + 1), clampIndex(j0 + 1), jitter);
    const rocks::Vec4d top = a * (1.0 - fx) + b * fx;
    const rocks::Vec4d bottom = c * (1.0 - fx) + d * fx;
    return top * (1.0 - fy) + bottom * fy;
}

// 실시간 capture run의 필터 전 위 face 격자 텍셀을 저해상도 참조의 bilinear와 견준다(허용은 장면 CL
// capture와 같고 절대 허용에 capture 노출을 곱한다). jitter 0.5에서 맞지 않으면 ± 0.01에서도 보고,
// 그래도 맞지 않는데 투과율이 jitter마다 다르면 층 경계로 센다.
CaptureFaceResult RealTimeCompareUpFace(const char* label,
                                        const VolumetricCloudSceneReadback& run) noexcept {
    CaptureFaceResult result;
    const rocks::render::RenderView& view = CaptureViewOf(run, VolumetricCloudCaptureUpFace);
    const rocks::int32 size = static_cast<rocks::int32>(run.captureSize);
    if (!CaptureFacesRead(run) || view.renderSize.x <= 0 || view.renderSize.x * 2 != size ||
        !(run.captureExposure > 0.0f)) {
        result.mismatches = 1;
        printf("    scene CL %s: capture cube or cloud face views were not read back (cube %u, "
               "face view %d, exposure %g)\n",
               label, run.captureSize, view.renderSize.x, static_cast<double>(run.captureExposure));
        return result;
    }

    const double absolute = CaptureAbsolute * static_cast<double>(run.captureExposure);
    const auto near = [absolute](const rocks::Vec3d& actual,
                                 const rocks::Vec4d& expected) noexcept {
        const double a[3] = {actual.x, actual.y, actual.z};
        const double e[3] = {expected.x, expected.y, expected.z};
        for (rocks::uint32 channel = 0; channel < 3; ++channel) {
            if (rocks::math::Abs(a[channel] - e[channel]) >
                absolute + CaptureRelative * rocks::math::Abs(e[channel])) {
                return false;
            }
        }

        return true;
    };
    const double offsets[] = {0.0, -CaptureBoundaryJitter, CaptureBoundaryJitter};
    for (rocks::int32 y = CaptureGridStart; y < size; y += CaptureGridStep) {
        for (rocks::int32 x = CaptureGridStart; x < size; x += CaptureGridStep) {
            const rocks::Vec3d actual = CaptureTexel(run, VolumetricCloudCaptureUpFace, x, y);
            bool matched = false;
            bool boundary = false;
            rocks::Vec4d expected;
            for (rocks::uint32 index = 0; !matched && index < 3; ++index) {
                const rocks::Vec4d candidate =
                    RealTimeBilinear(run, view, x, y, CaptureJitter + offsets[index]);
                if (index == 0) {
                    expected = candidate;
                }

                matched = near(actual, candidate);
                boundary = boundary || rocks::math::Abs(candidate.w - expected.w) >
                                           CaptureRelative * rocks::math::Abs(expected.w);
            }

            if (matched) {
                ++result.compared;
                result.lowest = rocks::math::Min(result.lowest, expected.x);
                result.highest = rocks::math::Max(result.highest, expected.x);
            } else if (boundary) {
                ++result.boundary;
            } else {
                if (result.mismatches == 0) {
                    printf("    scene CL %s texel (%d, %d): (%.6f, %.6f, %.6f) expected (%.6f, "
                           "%.6f, %.6f)\n",
                           label, x, y, actual.x, actual.y, actual.z, expected.x, expected.y,
                           expected.z);
                }

                ++result.mismatches;
                ++result.compared;
            }
        }
    }

    printf("    scene CL %s up face: %u texels compared (%u boundary, %u mismatches), red "
           "%.5f..%.5f\n",
           label, result.compared, result.boundary, result.mismatches, result.lowest,
           result.highest);
    return result;
}

// face 하나의 byte 범위가 같은가다.
bool RealTimeSameFace(const VolumetricCloudSceneReadback& left,
                      const VolumetricCloudSceneReadback& right, rocks::uint32 face) noexcept {
    if (!CaptureFacesRead(left) || !CaptureFacesRead(right) ||
        left.captureSize != right.captureSize) {
        return false;
    }

    const rocks::usize faceBytes = rocks::usize{left.captureSize} * left.captureSize * 8;
    return memcmp(left.captureFaces.Data() + face * faceBytes,
                  right.captureFaces.Data() + face * faceBytes, faceBytes) == 0;
}

} // namespace

void CheckVolumetricCloudCaptureScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudCaptureSceneRunCount],
    const VolumetricCloudSceneReadback& cloud, const VolumetricCloudSceneReadback& noCloud,
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& capture = runs[0];
    const VolumetricCloudSceneReadback& hidden = runs[1];
    const VolumetricCloudSceneReadback& fogHidden = runs[2];
    const VolumetricCloudSceneReadback& shadowSpace = runs[3];
    const VolumetricCloudSceneReadback& skyClouded = runs[4];
    const VolumetricCloudSceneReadback& skyClear = runs[5];

    // (1) capture face 구름 텍셀이 CPU 층 참조(jitter 0.5·반사 표본 수)와 맞고 주 view는 장면 CL
    // 구름 run과 byte 같다.
    const CaptureFaceResult face = CaptureCompareFace("capture", capture, nullptr);
    check(CaptureFacePasses(face), "scene CL capture face view traces the cloud at full "
                                   "resolution with the reflection sample counts");
    check(CaptureSameBytes(capture.color, cloud.color),
          "scene CL capture leaves the main view as the cloud run");
    check(!capture.captureShadowPresent,
          "scene CL capture builds no capture cloud shadow map without castCloudShadows");

    // (2) 구름 renderInMainPass 끔: 주 view는 구름 없는 run, capture face는 (1)과 byte 같다.
    check(CaptureSameBytes(hidden.color, noCloud.color),
          "scene CL capture with the cloud hidden in the main pass draws no main view cloud");
    check(CaptureFacesRead(hidden) && CaptureSameBytes(hidden.captureFaces, capture.captureFaces),
          "scene CL capture with the cloud hidden in the main pass still draws the capture faces");

    // (3) height fog renderInMainPass 끔: 주 view는 안개 없는 (1)과 byte 같고 capture face는 추적
    // 안 안개와 하늘 안개를 얹은 값이다.
    check(CaptureSameBytes(fogHidden.color, capture.color),
          "scene CL capture with the fog hidden in the main pass draws no main view fog");
    const rocks::render::HeightFogConstants fog = rocks::render::ComputeHeightFogConstants(
        VolumetricCloudSceneFogDesc(fogHidden.mode),
        CaptureViewOf(fogHidden, VolumetricCloudCaptureUpFace).cameraLocation.z, nullptr,
        rocks::render::HeightFogAtmosphereInputs{});
    const CaptureFaceResult fogged = CaptureCompareFace("capture fog", fogHidden, &fog);
    printf("    scene CL capture fog: %u texels changed > %.0f%%\n", fogged.effective,
           CaptureFogEffect * 100.0);
    check(CaptureFacePasses(fogged) && fogged.effective >= CaptureFogMinEffective,
          "scene CL capture face applies the fog hidden in the main pass inside the trace");

    // (4) capture 맵 공간: 첫 face 카메라(capture 위치)가 기준이고 주 view 맵과 다르다.
    const rocks::render::VolumetricCloudShadowMap expectedSpace =
        rocks::render::VolumetricCloudShadowMapOf(
            rocks::render::VolumetricCloudLayerOf(VolumetricCloudSceneCloud(),
                                                  rocks::render::RenderSkyAtmosphereDesc{}),
            VolumetricCloudSceneSun(shadowSpace.mode), shadowSpace.captureCloudSettings,
            CaptureViewOf(shadowSpace, 0).cameraLocation,
            rocks::render::VolumetricCloudCaptureShadowFrameIndex);
    const double anchorError =
        (shadowSpace.captureShadowSpace.anchorCm - expectedSpace.anchorCm).Length();
    const double apart =
        (shadowSpace.captureShadowSpace.anchorCm - shadowSpace.shadowSpace.anchorCm).Length();
    const rocks::render::VolumetricCloudShadowMap& captured = shadowSpace.captureShadowSpace;
    const rocks::int32 tracing = static_cast<rocks::int32>(captured.tracingResolution);
    const bool noOffset = captured.tracingOffset == rocks::IntVec2(0, 0) &&
                          captured.tracingOffset == expectedSpace.tracingOffset;
    const bool tracedMap = captured.tracingResolution == expectedSpace.tracingResolution &&
                           shadowSpace.captureShadowMapSize.x <= tracing &&
                           shadowSpace.captureShadowMapSize.y <= tracing;
    printf("    scene CL capture shadow space: capture map %s, main map %s, anchor error %g cm, "
           "%.1f km from the main map anchor, tracing %u (scale %u, offset %d, %d), map %d x %d, "
           "other faces with a map %u\n",
           shadowSpace.captureShadowPresent ? "present" : "missing",
           shadowSpace.shadowPresent ? "present" : "missing", anchorError, apart / CaptureKmToCm,
           captured.tracingResolution, captured.tracingScale, captured.tracingOffset.x,
           captured.tracingOffset.y, shadowSpace.captureShadowMapSize.x,
           shadowSpace.captureShadowMapSize.y, shadowSpace.captureShadowOtherFaces);
    check(shadowSpace.captureShadowPresent && shadowSpace.shadowPresent &&
              anchorError <= CaptureShadowAnchorToleranceCm && apart >= CaptureShadowApartCm,
          "scene CL capture builds its cloud shadow map around the capture position");
    check(noOffset && tracedMap,
          "scene CL capture cloud shadow map traces without the temporal offset and keeps the "
          "traced resolution (no view state)");
    check(shadowSpace.captureShadowOtherFaces == 0,
          "scene CL capture builds one cloud shadow map per capture job");

    // (5) 비실시간 sky light capture는 구름을 찍는다: 필터 전 위 face가 CPU 층 참조와 맞고 구름
    // 없는 run의 위 face는 0이다(개정 453).
    const CaptureFaceResult skyFace = CaptureCompareFace("sky light capture", skyClouded, nullptr);
    check(CaptureFacePasses(skyFace), "scene CL sky light scene capture traces the cloud like the "
                                      "CPU layer reference");
    const bool clearRead = CaptureFacesRead(skyClear);
    const double clear = clearRead ? CaptureFaceMean(skyClear, VolumetricCloudCaptureUpFace) : 0.0;
    printf("    scene CL sky light scene capture: up face mean without clouds %.6f\n", clear);
    check(clearRead && clear <= CaptureSkyClearMax,
          "scene CL sky light scene capture without clouds leaves the up face black");
}

void CheckVolumetricCloudRealTimeCaptureScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudRealTimeCaptureSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& clouded = runs[0];
    const VolumetricCloudSceneReadback& hidden = runs[1];
    const VolumetricCloudSceneReadback& clear = runs[2];
    const VolumetricCloudSceneReadback& lower = runs[3];
    const VolumetricCloudSceneReadback& sliced = runs[4];

    // (1) 필터 전 위 face가 저해상도 추적(cube ÷ 2)의 bilinear·capture 노출과 맞는다.
    const CaptureFaceResult face = RealTimeCompareUpFace("real-time capture", clouded);
    check(CaptureFacePasses(face), "scene CL real-time sky light capture composes the low "
                                   "resolution cloud faces like the CPU layer reference");

    // (2) 구름 visibleInRealTimeSkyCaptures 끔은 구름 없는 capture와 byte 같다.
    check(CaptureSameBytes(hidden.captureFaces, clear.captureFaces) &&
              !CaptureSameBytes(hidden.captureFaces, clouded.captureFaces),
          "scene CL real-time sky light capture leaves out a cloud hidden in real-time captures");

    // (3) 아래 반구 단색: 아래 face는 모두 단색 × 노출 × 비율(하늘 0, 아래로는 구름 없음)이고 위
    // face는 (1)과 byte 같다.
    rocks::uint32 lowerTexels = 0;
    rocks::uint32 lowerMismatches = 0;
    const bool lowerRead = CaptureFacesRead(lower) && lower.captureExposure > 0.0f;
    const rocks::Vec3d lowerExpected =
        VolumetricCloudRealTimeLowerHemisphere * (static_cast<double>(lower.captureExposure) *
                                                  VolumetricCloudRealTimeLowerHemisphereCoverage);
    const rocks::int32 lowerSize = static_cast<rocks::int32>(lower.captureSize);
    for (rocks::int32 y = 0; lowerRead && y < lowerSize; ++y) {
        for (rocks::int32 x = 0; x < lowerSize; ++x) {
            const rocks::Vec3d texel = CaptureTexel(lower, VolumetricCloudCaptureDownFace, x, y);
            ++lowerTexels;
            const double values[3] = {texel.x, texel.y, texel.z};
            const double expected[3] = {lowerExpected.x, lowerExpected.y, lowerExpected.z};
            bool matches = true;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                matches = matches && rocks::math::Abs(values[channel] - expected[channel]) <=
                                         RealTimeLowerRelative * expected[channel];
            }

            if (!matches && lowerMismatches++ == 0) {
                printf("    scene CL real-time lower hemisphere texel (%d, %d): (%.6f, %.6f, %.6f) "
                       "expected (%.6f, %.6f, %.6f)\n",
                       x, y, texel.x, texel.y, texel.z, lowerExpected.x, lowerExpected.y,
                       lowerExpected.z);
            }
        }
    }

    printf("    scene CL real-time lower hemisphere: %u down face texels, %u mismatches\n",
           lowerTexels, lowerMismatches);
    check(lowerRead && lowerTexels != 0 && lowerMismatches == 0,
          "scene CL real-time sky light capture covers the lower hemisphere with the solid color");
    check(RealTimeSameFace(lower, clouded, VolumetricCloudCaptureUpFace),
          "scene CL real-time sky light capture keeps the upper hemisphere clouds under a lower "
          "hemisphere color");

    // (4) 시간 분할 한 바퀴 뒤 capture cube는 한 프레임 전부 찍은 cube와 byte 같다.
    check(CaptureSameBytes(sliced.captureFaces, clouded.captureFaces),
          "scene CL time sliced real-time sky light capture matches the full capture after one "
          "cycle");

    // (5) capture job은 구름 그림자 맵을 만들지만 capture face view는 Forward+라(30장 RS7b) 불투명
    // 표면이 구름 그림자를 받지 않는다(UE forward base pass와 같다 — 반투명·물·구름 추적만 맵을
    // 읽는다). 표면 강도 0 run과 아래 face가 byte 같다(개정 515).
    const VolumetricCloudSceneReadback& surface = runs[5];
    const VolumetricCloudSceneReadback& surfaceNone = runs[6];
    const bool surfaceRead = CaptureFacesRead(surface) && CaptureFacesRead(surfaceNone);
    const double shadowed =
        surfaceRead ? CaptureFaceMean(surface, VolumetricCloudCaptureDownFace) : 0.0;
    const double unshadowed =
        surfaceRead ? CaptureFaceMean(surfaceNone, VolumetricCloudCaptureDownFace) : 0.0;
    printf("    scene CS capture surface: down face mean %.6f with cloud shadows, %.6f without, "
           "capture map %s\n",
           shadowed, unshadowed, surface.captureShadowPresent ? "present" : "missing");
    check(surfaceRead && surface.captureShadowPresent && unshadowed > 0.0 &&
              RealTimeSameFace(surface, surfaceNone, VolumetricCloudCaptureDownFace),
          "scene CS capture face views (Forward+) leave opaque surfaces without cloud shadows "
          "while the capture job builds its cloud shadow map");
}

} // namespace sandbox
