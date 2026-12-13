#include "MaterialSceneShadingModels.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VoxelConeTracing.h>
#include <stdio.h>
#include <string.h>

// 장면 V(Docs/Design/Renderer 36.4a절 VC3b — voxel AO) 대조다.
namespace sandbox {

namespace {

// GPU(float translated world·float 행렬)와 CPU(double world) 추적의 허용 오차다(RGBA8 반올림
// 0.5/255 포함). cone 걸음의 이산 판정(단계 선택·창 경계·불투명 끝)이 위치 반올림으로 갈리는 경계
// 픽셀은 허용 밖일 수 있어 그 비율에 상한을 둔다.
constexpr double VoxelSceneTolerance = 0.03;
constexpr double VoxelSceneMismatchFraction = 0.01;
// 가려졌다고 보는 가시도와 그런 픽셀 하한(공허 방지 — 선반 아래 바닥·벽과 바닥 모서리)이다.
constexpr double VoxelSceneOccludedVisibility = 0.9;
constexpr rocks::uint32 VoxelSceneMinOccluded = 200;
// 두 경로 법선이 같다고 보는 차(단위 법선 거리)와 그 픽셀의 경로 AO 허용이다.
constexpr double VoxelScenePathNormalTolerance = 0.02;
constexpr double VoxelScenePathTolerance = 0.03;
constexpr rocks::uint32 VoxelScenePrinted = 4;
// RGB10A2Unorm 채널 최대값과 비트 폭이다.
constexpr rocks::uint32 VoxelSceneTenBitMax = 1023;
constexpr rocks::uint32 VoxelSceneTenBits = 10;

double VoxelSceneDepthAt(const rocks::Array<rocks::uint8>& depth, rocks::usize pixel) noexcept {
    float value = 0.0f;
    memcpy(&value, depth.Data() + pixel * sizeof(float), sizeof(float));
    return value;
}

// 셰이더 VoxelSvPositionToTranslatedWorld와 같은 식(double)이다.
rocks::Vec3d VoxelSceneTranslated(const rocks::render::RenderView& view, double svX, double svY,
                                  double deviceZ) noexcept {
    const double ndcX =
        (svX - static_cast<double>(view.viewRectMin.x)) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY =
        1.0 - (svY - static_cast<double>(view.viewRectMin.y)) / view.renderSize.y * 2.0;
    const rocks::Vec4d h = rocks::Vec4d(ndcX, ndcY, deviceZ, 1.0) * view.clipToTranslatedWorld;
    return h.Xyz() * (1.0 / h.w);
}

double VoxelSceneSmallerDelta(double left, double mid, double right) noexcept {
    const double a = mid - left;
    const double b = right - mid;
    return rocks::math::Abs(a) < rocks::math::Abs(b) ? a : b;
}

// 셰이더 VoxelReconstructNormal과 같은 깊이 재구성 법선(정규화 안 함)이다.
rocks::Vec3d VoxelSceneDepthNormal(const rocks::render::RenderView& view,
                                   const rocks::Array<rocks::uint8>& depth, rocks::IntVec2 size,
                                   rocks::int32 x, rocks::int32 y) noexcept {
    const auto at = [&](rocks::int32 px, rocks::int32 py) noexcept {
        px = rocks::math::Min(rocks::math::Max(px, 0), size.x - 1);
        py = rocks::math::Min(rocks::math::Max(py, 0), size.y - 1);
        return VoxelSceneDepthAt(depth, static_cast<rocks::usize>(py) * size.x + px);
    };
    const double mid = at(x, y);
    const double ddx = VoxelSceneSmallerDelta(at(x - 1, y), mid, at(x + 1, y));
    const double ddy = VoxelSceneSmallerDelta(at(x, y - 1), mid, at(x, y + 1));
    const double svX = x + 0.5;
    const double svY = y + 0.5;
    const rocks::Vec3d center = VoxelSceneTranslated(view, svX, svY, mid);
    const rocks::Vec3d right = VoxelSceneTranslated(view, svX + 1.0, svY, mid + ddx) - center;
    const rocks::Vec3d down = VoxelSceneTranslated(view, svX, svY + 1.0, mid + ddy) - center;
    return Cross(right, down);
}

rocks::Vec3d VoxelSceneGBufferNormal(const rocks::Array<rocks::uint8>& gbufferA,
                                     rocks::usize pixel) noexcept {
    rocks::uint32 packed = 0;
    memcpy(&packed, gbufferA.Data() + pixel * sizeof(rocks::uint32), sizeof(rocks::uint32));
    const auto channel = [packed](rocks::uint32 index) noexcept {
        return static_cast<double>((packed >> (index * VoxelSceneTenBits)) & VoxelSceneTenBitMax) /
                   VoxelSceneTenBitMax * 2.0 -
               1.0;
    };
    return rocks::Vec3d(channel(0), channel(1), channel(2));
}

// 한 경로의 CPU 참조 가시도다(하늘·법선 0은 1).
double VoxelSceneReference(const rocks::render::VoxelOpacitySource& source,
                           const rocks::render::RenderView& view, double deviceZ, rocks::int32 x,
                           rocks::int32 y, const rocks::Vec3d& normal) noexcept {
    if (!(deviceZ > 0.0)) {
        return 1.0;
    }

    const double lengthSquared = normal.LengthSquared();
    if (!(lengthSquared > 0.0)) {
        return 1.0;
    }

    const rocks::Vec3d world =
        VoxelSceneTranslated(view, x + 0.5, y + 0.5, deviceZ) + view.cameraLocation;
    return rocks::render::TraceVoxelAmbientOcclusion(
        source, world, normal * (1.0 / rocks::math::Sqrt(lengthSquared)));
}

} // namespace

void CheckVoxelConeTracingScene(const char* label, const ShadingModelSceneReadback& run,
                                ShadingModelSceneCheck check) noexcept {
    check(run.voxelPresent, "scene V voxel frame reads back");
    if (!run.voxelPresent) {
        return;
    }

    const rocks::IntVec2 size = run.size;
    const rocks::usize pixelCount = static_cast<rocks::usize>(size.x) * size.y;
    const char* const pathNames[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const VoxelSceneViewReadback& voxel = run.voxel[path];
        const rocks::render::RenderView& view = voxel.view;
        const rocks::render::VoxelOpacitySource source{
            run.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
            rocks::Span<const rocks::IntVec3>(voxel.origins, run.voxelSettings.levels)};
        rocks::uint32 compared = 0;
        rocks::uint32 mismatches = 0;
        rocks::uint32 occluded = 0;
        double largest = 0.0;
        for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
            for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x;
                 ++x) {
                const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
                const double deviceZ = VoxelSceneDepthAt(voxel.depth, pixel);
                const rocks::Vec3d normal =
                    path == VoxelSceneDeferredPath
                        ? VoxelSceneGBufferNormal(run.indirectGbufferA, pixel)
                        : VoxelSceneDepthNormal(view, voxel.depth, size, x, y);
                const double expected = VoxelSceneReference(source, view, deviceZ, x, y, normal);
                const double gpu = voxel.screen[pixel * 4] / 255.0;
                const double error = rocks::math::Abs(gpu - expected);
                largest = rocks::math::Max(largest, error);
                ++compared;
                occluded += gpu < VoxelSceneOccludedVisibility ? 1u : 0u;
                if (error > VoxelSceneTolerance) {
                    if (mismatches < VoxelScenePrinted) {
                        printf("    %s scene V %s pixel (%d, %d): gpu %.4f expected %.4f\n", label,
                               pathNames[path], x, y, gpu, expected);
                    }

                    ++mismatches;
                }
            }
        }

        printf("    %s scene V %s voxel AO: compared %u, mismatches %u, largest %.4f, occluded "
               "%u\n",
               label, pathNames[path], compared, mismatches, largest, occluded);
        check(compared == pixelCount &&
                  mismatches <= static_cast<rocks::uint32>(compared * VoxelSceneMismatchFraction),
              "scene V voxel AO matches the CPU cone trace reference");
        check(occluded >= VoxelSceneMinOccluded, "scene V voxel AO occludes enough pixels");
    }

    // 두 경로: 같은 깊이·같은 법선(GBuffer 법선과 깊이 재구성 법선이 같다)인 픽셀은 같은 AO다.
    const VoxelSceneViewReadback& forward = run.voxel[VoxelSceneForwardPath];
    const VoxelSceneViewReadback& deferred = run.voxel[VoxelSceneDeferredPath];
    rocks::uint32 agreed = 0;
    rocks::uint32 differ = 0;
    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
            const double depth = VoxelSceneDepthAt(deferred.depth, pixel);
            if (!(depth > 0.0) || depth != VoxelSceneDepthAt(forward.depth, pixel)) {
                continue;
            }

            const rocks::Vec3d gbuffer = VoxelSceneGBufferNormal(run.indirectGbufferA, pixel);
            const rocks::Vec3d reconstructed =
                VoxelSceneDepthNormal(forward.view, forward.depth, size, x, y);
            const auto unit = [](const rocks::Vec3d& value) noexcept {
                const double length = value.Length();
                return length > 0.0 ? value * (1.0 / length) : value;
            };
            if ((unit(gbuffer) - unit(reconstructed)).Length() > VoxelScenePathNormalTolerance) {
                continue;
            }

            ++agreed;
            const double a = forward.screen[pixel * 4] / 255.0;
            const double b = deferred.screen[pixel * 4] / 255.0;
            differ += rocks::math::Abs(a - b) > VoxelScenePathTolerance ? 1u : 0u;
        }
    }

    // 진단이다: 두 경로는 같은 함수·같은 voxel 자료로 각자 CPU 참조와 맞는다(위 대조). 법선 출처
    // (GBuffer A 10 bit 대 깊이 재구성)가 조금만 달라도 cone이 모서리를 스치는 픽셀은 AO가 크게
    // 갈리므로 경로 사이 값은 판정하지 않는다(30.4절 SSAO 두 경로 비교와 같은 이유).
    printf("    %s scene V paths: same-normal pixels %u, differ %u (diagnostic)\n", label, agreed,
           differ);
    check(agreed > 0, "scene V Forward+ and Deferred views share surfaces");
}

} // namespace sandbox
