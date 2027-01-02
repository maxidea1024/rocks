#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VolumetricCloud.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 직교(Docs/Design/Renderer 44.5f절 VC6e) 대조다. 직교 view는 구름을 직접 배치(전체 해상도·
// 주 표본 수·파란 잡음 jitter)로 장면 색에 추적한다(배경 하늘 0 — 장면 색 rgb = 구름 휘도 × 노출).
// 광선 원점은 픽셀 근평면 점, 방향은 view forward이고, 원점이 층 꼭대기 구 안이면 구름이 없다(UE
// VolumetricCloud.usf:563–569).
namespace sandbox {

namespace {

// 격자 시작·간격, 꼭대기 경계 제외 거리(cm — GPU float 고도 오차), 구름 쪽·배경 쪽 최소 수다.
constexpr rocks::int32 OrthoGridStart = 8;
constexpr rocks::int32 OrthoGridStep = 16;
constexpr double OrthoTopMarginCm = 500.0;
constexpr rocks::uint32 OrthoMinimumCompared = 50;
constexpr rocks::uint32 OrthoMinimumBackground = 50;
// 대조 허용(장면 CL 대조와 같다 — 상대 2%, 절대 2e-3 × 노출), 층 경계 비율 상한, 배경
// 허용이다.
constexpr double OrthoRelative = 0.02;
constexpr double OrthoAbsolute = 2.0e-3;
constexpr double OrthoMaxBoundaryRatio = 0.02;
constexpr double OrthoBackground = 1.0e-3;
constexpr double OrthoKmToCm = 100000.0;
constexpr double OrthoNearDeviceDepth = 1.0;

double OrthoHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

bool OrthoNear(double actual, double expected, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <=
           absolute + OrthoRelative * rocks::math::Abs(expected);
}

// 장면 색 텍셀 rgb가 참조 rgb × 노출과 맞는가다.
bool OrthoMatches(const rocks::Vec3d& actual, const rocks::Vec4d& expected,
                  double exposure) noexcept {
    const double absolute = OrthoAbsolute * exposure;
    return OrthoNear(actual.x, expected.x * exposure, absolute) &&
           OrthoNear(actual.y, expected.y * exposure, absolute) &&
           OrthoNear(actual.z, expected.z * exposure, absolute);
}

} // namespace

void CheckVolumetricCloudOrthoScene(const VolumetricCloudSceneReadback& run,
                                    VolumetricCloudSceneCheck check) noexcept {
    const rocks::render::RenderView& view = run.view;
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const bool read = run.present && pixels != 0 && run.color.Size() == pixels * 8 &&
                      view.projection == rocks::render::ViewProjection::Orthographic &&
                      view.preExposure > 0.0f;
    check(read, "scene CL orthographic run reads back its orthographic scene color");
    if (!read) {
        return;
    }

    const rocks::render::VolumetricCloudLayer layer = rocks::render::VolumetricCloudLayerOf(
        VolumetricCloudSceneCloud(), rocks::render::RenderSkyAtmosphereDesc{});
    // view forward(translated world — translatedWorldToView의 z 열)다.
    const rocks::Mat4d& toView = view.translatedWorldToView;
    const rocks::Vec3d forward =
        rocks::Vec3d(toView.At(0, 2), toView.At(1, 2), toView.At(2, 2)).TryNormalize().Value();
    const double exposure = static_cast<double>(view.preExposure);
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    rocks::uint32 mismatched = 0;
    rocks::uint32 background = 0;
    rocks::uint32 lit = 0;
    for (rocks::int32 y = OrthoGridStart; y < run.size.y; y += OrthoGridStep) {
        for (rocks::int32 x = OrthoGridStart; x < run.size.x; x += OrthoGridStep) {
            // 픽셀 중심 근평면 점(셰이더와 같다 — jitter 뺀 행렬)이 광선 원점이다.
            const double ndcX = (x + 0.5) / run.size.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / run.size.y * 2.0;
            const rocks::Vec4d nearPoint = view.clipToTranslatedWorldNoJitter.TransformVector4(
                rocks::Vec4d(ndcX, ndcY, OrthoNearDeviceDepth, 1.0));
            const rocks::Vec3d originCm =
                view.cameraLocation + rocks::Vec3d(nearPoint.x / nearPoint.w,
                                                   nearPoint.y / nearPoint.w,
                                                   nearPoint.z / nearPoint.w);
            const double aboveTopCm =
                ((originCm * (1.0 / OrthoKmToCm)) - layer.centerKm).Length() * OrthoKmToCm -
                layer.topRadiusKm * OrthoKmToCm;
            if (rocks::math::Abs(aboveTopCm) < OrthoTopMarginCm) {
                continue;
            }

            const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
            const rocks::Vec3d actual(OrthoHalf(run.color, pixel * 4),
                                      OrthoHalf(run.color, pixel * 4 + 1),
                                      OrthoHalf(run.color, pixel * 4 + 2));
            if (aboveTopCm < 0.0) {
                // 꼭대기 구 안 원점은 구름이 없다(배경 0).
                ++background;
                if (rocks::math::Max(actual.x, rocks::math::Max(actual.y, actual.z)) >
                    OrthoBackground) {
                    ++lit;
                    if (lit == 1) {
                        printf("    scene CL ortho inside texel (%d, %d): (%.5f, %.5f, %.5f)\n", x,
                               y, actual.x, actual.y, actual.z);
                    }
                }

                continue;
            }

            ++compared;
            const double jitter = VolumetricCloudSceneBlueNoiseJitter(run, x, y);
            const rocks::render::VolumetricCloudLayerReferenceResult expected =
                VolumetricCloudSceneOrthoReference(run.mode, originCm, forward, jitter,
                                                   view.orthoFarPlane);
            bool matched = false;
            bool layerBoundary = false;
            const double edge = VolumetricCloudSceneOrthoEdgeJitter(run.mode, originCm, forward,
                                                                    jitter, view.orthoFarPlane);
            const double offsets[] = {0.0, -edge, edge};
            for (const double offset : offsets) {
                const rocks::render::VolumetricCloudLayerReferenceResult candidate =
                    VolumetricCloudSceneOrthoReference(run.mode, originCm, forward, jitter + offset,
                                                       view.orthoFarPlane);
                if (OrthoMatches(actual, candidate.color, exposure)) {
                    matched = true;
                    break;
                }

                layerBoundary =
                    layerBoundary || !OrthoNear(candidate.color.w, expected.color.w, OrthoAbsolute);
            }

            if (matched) {
                continue;
            }

            if (layerBoundary) {
                ++boundary;
                continue;
            }

            ++mismatched;
            if (mismatched == 1) {
                printf("    scene CL ortho texel (%d, %d): (%.5f, %.5f, %.5f), expected "
                       "(%.5f, %.5f, %.5f) x exposure %.4f\n",
                       x, y, actual.x, actual.y, actual.z, expected.color.x, expected.color.y,
                       expected.color.z, exposure);
            }
        }
    }

    const double boundaryLimit =
        rocks::math::Max(1.0, OrthoMaxBoundaryRatio * static_cast<double>(compared));
    check(compared >= OrthoMinimumCompared && mismatched == 0 &&
              static_cast<double>(boundary) <= boundaryLimit,
          "scene CL orthographic clouds match the CPU layer reference from per-pixel near-plane "
          "origins");
    check(background >= OrthoMinimumBackground && lit == 0,
          "scene CL orthographic rays starting inside the cloud top sphere draw no cloud");
    printf("    scene CL ortho: %u compared, %u mismatched, %u boundary, %u inside (%u lit)\n",
           compared, mismatched, boundary, background, lit);
}

} // namespace sandbox
