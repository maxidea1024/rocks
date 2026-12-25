#include "MaterialSceneShadingModels.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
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

// 장면 V 머티리얼 기본색이다(M_LitConstant·M_Subsurface — 둘이 맞닿은 voxel은 둘의 사이 값)와
// 회색 대체(덮음 없음)·허용(RGBA8 반올림 + 가산 평균 반올림)이다.
constexpr double VoxelSceneLitAlbedo[3] = {0.8, 0.5, 0.3};
constexpr double VoxelSceneSubsurfaceAlbedo[3] = {0.7, 0.6, 0.5};
constexpr double VoxelSceneFallbackAlbedo = 0.5;
constexpr double VoxelSceneAlbedoTolerance = 3.0 / 255.0;
// 재질 voxel 하한(공허 방지)과 축 정렬 법선(면 법선 — 장면은 축 정렬 상자뿐) 비율 하한, emissive
// 상한(M_LitConstant 0.01 — 다른 머티리얼은 0)이다.
constexpr rocks::uint32 VoxelSceneMinMaterialVoxels = 1000;
constexpr double VoxelSceneAxisAlignedFraction = 0.9;
constexpr double VoxelSceneAxisComponent = 0.99;
constexpr double VoxelSceneMaxEmissive = 0.011;

// 두 머티리얼 사이 선분까지 거리다(맞닿은 voxel의 평균 — 끝점이면 그 머티리얼).
double VoxelSceneAlbedoDistance(const double (&albedo)[3]) noexcept {
    double direction[3];
    double lengthSquared = 0.0;
    double along = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        direction[axis] = VoxelSceneSubsurfaceAlbedo[axis] - VoxelSceneLitAlbedo[axis];
        lengthSquared += direction[axis] * direction[axis];
        along += (albedo[axis] - VoxelSceneLitAlbedo[axis]) * direction[axis];
    }

    const double t = rocks::math::Min(rocks::math::Max(along / lengthSquared, 0.0), 1.0);
    double distance = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        distance = rocks::math::Max(
            distance,
            rocks::math::Abs(albedo[axis] - (VoxelSceneLitAlbedo[axis] + t * direction[axis])));
    }

    return distance;
}

// 재질 atlas를 대조한다(36.4b절 VC4a): opacity가 있는 voxel의 albedo는 장면 머티리얼 기본색(또는
// 둘 사이·회색 대체), 방향 있는 법선은 대부분 축 정렬(상자 면), emissive는 머티리얼 값 안이다.
// 표면 깊이 축(emissive a — 36.6e절 BW5e)은 0–3 정수이고, 축이 있으면 법선이 방향 있고 축 정렬
// 법선이면 그 주축이다(albedo a는 표면 깊이 0–1이라 byte 범위 그대로).
void CheckVoxelMaterialAtlases(const char* label, const ShadingModelSceneReadback& run,
                               const VoxelSceneViewReadback& voxel,
                               ShadingModelSceneCheck check) noexcept {
    const rocks::usize resolution = run.voxelSettings.brickPoolResolution;
    const rocks::usize texels = resolution * resolution * resolution;
    const bool sized = voxel.atlas.Size() == texels * 4 && voxel.albedo.Size() == texels * 4 &&
                       voxel.normal.Size() == texels * 4 && voxel.emissive.Size() == texels * 8;
    check(sized, "scene V voxel material atlases read back");
    if (!sized) {
        return;
    }

    // 페이지 표가 가리키는 brick만 본다(나머지 atlas 내용은 정해지지 않았다 — 장치가 0으로 채우지
    // 않을 수 있다).
    rocks::SystemAllocator allocator;
    rocks::Array<rocks::uint8> assigned(allocator);
    if (!assigned.TryResize(texels)) {
        check(false, "scene V voxel brick mask allocates");
        return;
    }

    for (rocks::usize texel = 0; texel < texels; ++texel) {
        assigned[texel] = 0;
    }

    for (const rocks::uint32 brick : voxel.pageTable) {
        if (brick == rocks::render::VoxelNoBrick) {
            continue;
        }

        const rocks::IntVec3 origin = rocks::render::VoxelBrickOrigin(run.voxelSettings, brick);
        for (rocks::uint32 z = 0; z < rocks::render::VoxelBrickSize; ++z) {
            for (rocks::uint32 y = 0; y < rocks::render::VoxelBrickSize; ++y) {
                for (rocks::uint32 x = 0; x < rocks::render::VoxelBrickSize; ++x) {
                    assigned[((origin.z + z) * resolution + (origin.y + y)) * resolution +
                             (origin.x + x)] = 1;
                }
            }
        }
    }

    rocks::uint32 opaque = 0;
    rocks::uint32 matched = 0;
    rocks::uint32 fallback = 0;
    rocks::uint32 wrong = 0;
    rocks::uint32 directed = 0;
    rocks::uint32 axisAligned = 0;
    rocks::uint32 emissiveWrong = 0;
    rocks::uint32 surfaced = 0;
    rocks::uint32 surfaceWrong = 0;
    for (rocks::usize texel = 0; texel < texels; ++texel) {
        if (assigned[texel] == 0 || voxel.atlas[texel * 4] == 0) {
            continue;
        }

        ++opaque;
        const rocks::uint8* albedo = voxel.albedo.Data() + texel * 4;
        const double value[3] = {albedo[0] / 255.0, albedo[1] / 255.0, albedo[2] / 255.0};
        const bool gray =
            rocks::math::Abs(value[0] - VoxelSceneFallbackAlbedo) <= VoxelSceneAlbedoTolerance &&
            rocks::math::Abs(value[1] - VoxelSceneFallbackAlbedo) <= VoxelSceneAlbedoTolerance &&
            rocks::math::Abs(value[2] - VoxelSceneFallbackAlbedo) <= VoxelSceneAlbedoTolerance;
        if (VoxelSceneAlbedoDistance(value) <= VoxelSceneAlbedoTolerance) {
            ++matched;
        } else if (gray) {
            ++fallback;
        } else {
            if (wrong < 4) {
                printf("    %s scene V voxel albedo texel %llu: (%u, %u, %u, %u)\n", label,
                       static_cast<unsigned long long>(texel), albedo[0], albedo[1], albedo[2],
                       albedo[3]);
            }

            ++wrong;
        }

        rocks::uint16 halves[4];
        memcpy(halves, voxel.emissive.Data() + texel * 8, sizeof(halves));
        for (int channel = 0; channel < 3; ++channel) {
            const double e = rocks::Float16{halves[channel]}.ToFloat();
            emissiveWrong += !(e >= 0.0 && e <= VoxelSceneMaxEmissive) ? 1u : 0u;
        }

        const double axisValue = rocks::Float16{halves[3]}.ToFloat();
        const bool axisValid = axisValue >= 0.0 &&
                               axisValue <= rocks::render::VoxelSurfaceAxisNone &&
                               axisValue == rocks::math::Floor(axisValue);
        const rocks::uint32 surfaceAxis =
            axisValid ? static_cast<rocks::uint32>(axisValue) : rocks::render::VoxelSurfaceAxisNone;
        surfaceWrong += axisValid ? 0u : 1u;
        const rocks::uint8* normal = voxel.normal.Data() + texel * 4;
        if (normal[3] != 0) {
            ++directed;
            const double n[3] = {normal[0] / 255.0 * 2.0 - 1.0, normal[1] / 255.0 * 2.0 - 1.0,
                                 normal[2] / 255.0 * 2.0 - 1.0};
            const double largest =
                rocks::math::Max(rocks::math::Abs(n[0]),
                                 rocks::math::Max(rocks::math::Abs(n[1]), rocks::math::Abs(n[2])));
            const bool aligned = largest >= VoxelSceneAxisComponent;
            axisAligned += aligned ? 1u : 0u;
            if (aligned && surfaceAxis != rocks::render::VoxelSurfaceAxisNone) {
                surfaceWrong += rocks::math::Abs(n[surfaceAxis]) == largest ? 0u : 1u;
            }
        } else {
            surfaceWrong += surfaceAxis == rocks::render::VoxelSurfaceAxisNone ? 0u : 1u;
        }

        surfaced += surfaceAxis != rocks::render::VoxelSurfaceAxisNone ? 1u : 0u;
    }

    printf("    %s scene V voxel material: opaque %u, albedo matched %u, gray %u, wrong %u, "
           "directed normals %u (axis aligned %u), emissive out of range %u, surface depth %u "
           "(wrong axis %u)\n",
           label, opaque, matched, fallback, wrong, directed, axisAligned, emissiveWrong, surfaced,
           surfaceWrong);
    check(surfaced > 0 && surfaceWrong == 0,
          "scene V voxel surface depth axes follow the voxel normals");
    check(matched >= VoxelSceneMinMaterialVoxels && wrong == 0,
          "scene V voxel albedo is the scene material base color");
    check(directed > 0 &&
              axisAligned >= static_cast<rocks::uint32>(directed * VoxelSceneAxisAlignedFraction),
          "scene V voxel normals follow the box faces");
    check(emissiveWrong == 0, "scene V voxel emissive is the scene material emissive");
}

// 주입 radiance 허용(RGBA16Float 반올림·float 대 double — 상대 + 절대)과 이산 판정(가시성 걸음
// 끝)이 갈리는 voxel 비율 상한, 빛을 받은 voxel 하한(공허 방지)이다.
constexpr double VoxelSceneRadianceRelative = 0.02;
constexpr double VoxelSceneRadianceAbsolute = 2.0e-3;
constexpr double VoxelSceneRadianceMismatchFraction = 0.01;
constexpr rocks::uint32 VoxelSceneMinLitVoxels = 1000;
constexpr double VoxelSceneLitRadiance = 1.0e-3;

// radiance atlas를 CPU 주입 참조(InjectVoxelRadianceReference — readback opacity·재질 atlas·페이지
// 표, run 광원)와 대조한다(36.4b절 VC4b). 페이지 표 brick의 voxel만 본다.
void CheckVoxelRadiance(const char* label, const ShadingModelSceneReadback& run,
                        const VoxelSceneViewReadback& voxel,
                        ShadingModelSceneCheck check) noexcept {
    CheckVoxelRelightRadiance(label, run.voxelSettings, voxel, VoxelSceneMinLitVoxels, check);
}

} // namespace

void CheckVoxelRelightRadiance(const char* label,
                               const rocks::render::VoxelConeTracingSettings& settings,
                               const VoxelSceneViewReadback& voxel, rocks::uint32 minLit,
                               ShadingModelSceneCheck check) noexcept {
    const rocks::usize resolution = settings.brickPoolResolution;
    const rocks::usize texels = resolution * resolution * resolution;
    check(voxel.radiance.Size() == texels * 8, "scene V voxel radiance reads back");
    if (voxel.radiance.Size() != texels * 8) {
        return;
    }

    // 직접 주입 radiance다(전파가 있으면 R₀ readback, 없으면 마지막 radiance가 R₀).
    const rocks::Array<rocks::uint8>& injected =
        voxel.directRadiance.IsEmpty() ? voxel.radiance : voxel.directRadiance;

    // 직접광 프레임 장면 광원이다(readback이 그 프레임 광원 표에서 만들었다).
    const rocks::Span<const rocks::render::VoxelInjectLight> lights = voxel.lights.View();

    const rocks::render::VoxelOpacitySource source{
        settings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, settings.levels)};
    const rocks::render::VoxelMaterialSource material{voxel.albedo.View(), voxel.normal.View(),
                                                      voxel.emissive.View()};
    // 태양 그림자 맵 run(36.6e절 BW5e)이면 readback 그림자 atlas·단계 자료로 태양 가시성을 낸다.
    const rocks::render::VoxelSunShadowSource sun{
        voxel.sunDepth.View(), voxel.sunAtlasSize,
        rocks::Span<const rocks::render::VoxelSunLevel>(voxel.sunLevels, settings.levels),
        voxel.sunLightIndex};
    const rocks::render::VoxelSunShadowSource* sunSource = voxel.sunShadowMap ? &sun : nullptr;
    const rocks::int32 pages = static_cast<rocks::int32>(settings.pagesPerAxis);
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 lit = 0;
    double largest = 0.0;
    for (rocks::uint32 level = 0; level < settings.levels; ++level) {
        const rocks::IntVec3 origin = voxel.origins[level];
        for (rocks::int32 z = 0; z < pages; ++z) {
            for (rocks::int32 y = 0; y < pages; ++y) {
                for (rocks::int32 x = 0; x < pages; ++x) {
                    const rocks::IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    const auto wrap = [pages](rocks::int32 value) noexcept {
                        const rocks::int32 r = value % pages;
                        return r < 0 ? r + pages : r;
                    };
                    const rocks::usize slot =
                        ((static_cast<rocks::usize>(level) * pages + wrap(page.z)) * pages +
                         wrap(page.y)) *
                            pages +
                        wrap(page.x);
                    // 페이지 칸의 두 층 brick이다(36.6c절 BW5c — 동적 층이 없으면 정적 brick 하나).
                    const rocks::uint32 entry = voxel.pageTable[slot];
                    const rocks::uint32 layerBricks[2] = {
                        rocks::render::VoxelStaticBrickOf(entry),
                        rocks::render::VoxelDynamicBrickOf(entry)};
                    for (const rocks::uint32 brick : layerBricks) {
                        if (brick == rocks::render::VoxelNoBrick) {
                            continue;
                        }

                        const rocks::IntVec3 brickOrigin =
                            rocks::render::VoxelBrickOrigin(settings, brick);
                        for (rocks::uint32 index = 0; index < 4096; ++index) {
                            const rocks::IntVec3 cell(index % 16, (index / 16) % 16, index / 256);
                            const rocks::usize texel =
                                ((static_cast<rocks::usize>(brickOrigin.z + cell.z) * resolution +
                                  (brickOrigin.y + cell.y)) *
                                     resolution +
                                 (brickOrigin.x + cell.x));
                            if (voxel.atlas[texel * 4] == 0) {
                                continue;
                            }

                            const rocks::Vec3d expected =
                                rocks::render::InjectVoxelRadianceReference(
                                    source, material, lights, level, page, brick, cell, sunSource);
                            rocks::uint16 halves[4];
                            memcpy(halves, injected.Data() + texel * 8, sizeof(halves));
                            const double gpu[3] = {rocks::Float16{halves[0]}.ToFloat(),
                                                   rocks::Float16{halves[1]}.ToFloat(),
                                                   rocks::Float16{halves[2]}.ToFloat()};
                            const double reference[3] = {expected.x, expected.y, expected.z};
                            bool same = true;
                            double brightest = 0.0;
                            for (int channel = 0; channel < 3; ++channel) {
                                const double error =
                                    rocks::math::Abs(gpu[channel] - reference[channel]);
                                largest = rocks::math::Max(largest, error);
                                same =
                                    same && error <= VoxelSceneRadianceAbsolute +
                                                         VoxelSceneRadianceRelative *
                                                             rocks::math::Abs(reference[channel]);
                                brightest = rocks::math::Max(brightest, reference[channel]);
                            }

                            ++compared;
                            lit += brightest > VoxelSceneLitRadiance ? 1u : 0u;
                            if (!same) {
                                if (mismatches < 4) {
                                    printf(
                                        "    %s scene V radiance level %u cell (%d, %d, %d): gpu "
                                        "(%.4f, %.4f, %.4f) expected (%.4f, %.4f, %.4f)\n",
                                        label, level, cell.x, cell.y, cell.z, gpu[0], gpu[1],
                                        gpu[2], reference[0], reference[1], reference[2]);
                                }

                                ++mismatches;
                            }
                        }
                    }
                }
            }
        }
    }

    printf("    %s scene V voxel radiance: compared %u, lit %u, mismatches %u, largest %.4f\n",
           label, compared, lit, mismatches, largest);
    check(compared > 0 && mismatches <= static_cast<rocks::uint32>(
                                            compared * VoxelSceneRadianceMismatchFraction),
          "scene V voxel radiance matches the CPU injection reference");
    check(lit >= minLit, "scene V voxel radiance lights enough voxels");
}

namespace {

// 화면 irradiance 허용(RGBA16Float·float 대 double — 상대 + 최대값 비율 절대)과 이산 판정 비율
// 상한, 빛을 받은 픽셀 하한이다.
constexpr double VoxelSceneIrradianceRelative = 0.03;
constexpr double VoxelSceneIrradianceAbsoluteFraction = 0.01;
constexpr double VoxelSceneIrradianceMismatchFraction = 0.01;
constexpr rocks::uint32 VoxelSceneMinIrradiancePixels = 500;
constexpr double VoxelSceneIrradianceVisible = 1.0e-3;

// 방향 run(36.6d절 BW5d)이면 GPU radiance readback에서 CPU 방향 atlas를 만든다(아니면 비운다 —
// 무방향 참조). out은 VoxelDirectionalTexelCount × 4 float다.
bool VoxelSceneBuildDirectional(const rocks::render::VoxelConeTracingSettings& settings,
                                const VoxelSceneViewReadback& voxel,
                                const rocks::Array<rocks::uint8>& radiance,
                                rocks::Array<float>& out) noexcept {
    out.Clear();
    if (!settings.directional) {
        return true;
    }

    if (!out.TryResize(rocks::render::VoxelDirectionalTexelCount(settings) * 4)) {
        return false;
    }

    const rocks::render::VoxelOpacitySource source{
        settings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, settings.levels)};
    return rocks::render::BuildVoxelDirectionalReference(source, radiance.View(), out.View());
}

// 방향 atlas 허용(RGBA16Float 대 float — 절대 + 상대)과 어긋남 비율 상한이다.
constexpr double VoxelSceneDirectionalAbsolute = 2.0e-3;
constexpr double VoxelSceneDirectionalRelative = 1.0e-2;
constexpr double VoxelSceneDirectionalMismatchFraction = 0.01;

double VoxelSceneHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// 직접광 프레임 화면 irradiance를 CPU 추적(TraceVoxelIrradiance — readback 깊이·법선·radiance)과
// 대조한다(36.4b절 VC4c).
void CheckVoxelIrradiance(const char* label, const ShadingModelSceneReadback& run,
                          rocks::uint32 path, ShadingModelSceneCheck check) noexcept {
    const VoxelSceneViewReadback& voxel = run.voxel[path];
    const VoxelSceneViewReadback& deferred = run.voxel[VoxelSceneDeferredPath];
    const rocks::IntVec2 size = run.size;
    const rocks::usize pixels = static_cast<rocks::usize>(size.x) * size.y;
    const bool ready = voxel.irradiance.Size() == pixels * 8 &&
                       voxel.directDepth.Size() == pixels * sizeof(float) &&
                       !deferred.radiance.IsEmpty() &&
                       (path != VoxelSceneDeferredPath ||
                        deferred.directGBufferA.Size() == pixels * sizeof(rocks::uint32));
    check(ready, "scene V irradiance frame reads back");
    if (!ready) {
        return;
    }

    rocks::Array<float> directional(deferred.radiance.GetAllocator());
    check(VoxelSceneBuildDirectional(run.voxelSettings, voxel, deferred.radiance, directional),
          "scene V irradiance directional reference builds");
    const rocks::render::VoxelOpacitySource source{
        run.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, run.voxelSettings.levels),
        directional.View()};
    const rocks::render::RenderView& view = voxel.view;
    // 가장 밝은 CPU irradiance(절대 허용의 기준)다.
    double brightest = 0.0;
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 visible = 0;
    double largest = 0.0;
    // 두 번 돈다(첫째는 가장 밝은 값 — 절대 허용 기준).
    for (int pass = 0; pass < 2; ++pass) {
        for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
            for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x;
                 ++x) {
                const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
                const double deviceZ = VoxelSceneDepthAt(voxel.directDepth, pixel);
                rocks::Vec3d reference(0.0, 0.0, 0.0);
                if (deviceZ > 0.0) {
                    const rocks::Vec3d normal =
                        path == VoxelSceneDeferredPath
                            ? VoxelSceneGBufferNormal(deferred.directGBufferA, pixel)
                            : VoxelSceneDepthNormal(view, voxel.directDepth, size, x, y);
                    const double lengthSquared = normal.LengthSquared();
                    if (lengthSquared > 0.0) {
                        const rocks::Vec3d world =
                            VoxelSceneTranslated(view, x + 0.5, y + 0.5, deviceZ) +
                            view.cameraLocation;
                        (void)rocks::render::TraceVoxelIrradiance(
                            source, deferred.radiance.View(), world,
                            normal * (1.0 / rocks::math::Sqrt(lengthSquared)), reference);
                    }
                }

                const double values[3] = {reference.x, reference.y, reference.z};
                if (pass == 0) {
                    for (const double value : values) {
                        brightest = rocks::math::Max(brightest, value);
                    }

                    continue;
                }

                bool same = true;
                bool lit = false;
                for (int channel = 0; channel < 3; ++channel) {
                    const double gpu = VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + channel);
                    const double error = rocks::math::Abs(gpu - values[channel]);
                    largest = rocks::math::Max(largest, error);
                    same = same && error <= VoxelSceneIrradianceAbsoluteFraction * brightest +
                                                VoxelSceneIrradianceRelative *
                                                    rocks::math::Abs(values[channel]);
                    lit = lit || gpu > VoxelSceneIrradianceVisible;
                }

                ++compared;
                visible += lit ? 1u : 0u;
                if (!same) {
                    if (mismatches < VoxelScenePrinted) {
                        printf("    %s scene V irradiance pixel (%d, %d): gpu (%.4f, %.4f, %.4f) "
                               "expected (%.4f, %.4f, %.4f)\n",
                               label, x, y, VoxelSceneHalfAt(voxel.irradiance, pixel * 4),
                               VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + 1),
                               VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + 2), values[0],
                               values[1], values[2]);
                    }

                    ++mismatches;
                }
            }
        }
    }

    printf("    %s scene V %s irradiance: compared %u, lit %u, mismatches %u, largest %.4f "
           "(brightest %.4f)\n",
           label, path == VoxelSceneDeferredPath ? "Deferred" : "Forward+", compared, visible,
           mismatches, largest, brightest);
    check(compared > 0 && mismatches <= static_cast<rocks::uint32>(
                                            compared * VoxelSceneIrradianceMismatchFraction),
          "scene V irradiance matches the CPU cone trace reference");
    check(visible >= VoxelSceneMinIrradiancePixels, "scene V irradiance reaches enough pixels");
}

} // namespace

// bounce 전파(36.4c절 VC5)를 대조한다: 마지막 radiance R₁이 CPU 참조(BounceVoxelRadianceReference —
// readback R₀·재질)와 허용 안이고, R₀보다 작지 않으며 더해진 voxel이 충분하다.
void CheckVoxelBounce(const char* label, const rocks::render::VoxelConeTracingSettings& settings,
                      const VoxelSceneViewReadback& voxel, rocks::uint32 minAdded,
                      ShadingModelSceneCheck check) noexcept {
    const rocks::usize resolution = settings.brickPoolResolution;
    const rocks::usize texels = resolution * resolution * resolution;
    const bool ready =
        voxel.directRadiance.Size() == texels * 8 && voxel.radiance.Size() == texels * 8;
    check(ready, "scene V bounce radiance reads back");
    if (!ready) {
        return;
    }

    const rocks::render::VoxelOpacitySource source{
        settings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, settings.levels)};
    const rocks::render::VoxelMaterialSource material{voxel.albedo.View(), voxel.normal.View(),
                                                      voxel.emissive.View()};
    const rocks::int32 pages = static_cast<rocks::int32>(settings.pagesPerAxis);
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 added = 0;
    rocks::uint32 dimmer = 0;
    double largest = 0.0;
    const auto wrap = [pages](rocks::int32 value) noexcept {
        const rocks::int32 r = value % pages;
        return r < 0 ? r + pages : r;
    };
    for (rocks::uint32 level = 0; level < settings.levels; ++level) {
        const rocks::IntVec3 origin = voxel.origins[level];
        for (rocks::int32 z = 0; z < pages; ++z) {
            for (rocks::int32 y = 0; y < pages; ++y) {
                for (rocks::int32 x = 0; x < pages; ++x) {
                    const rocks::IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    const rocks::usize slot =
                        ((static_cast<rocks::usize>(level) * pages + wrap(page.z)) * pages +
                         wrap(page.y)) *
                            pages +
                        wrap(page.x);
                    // 페이지 칸의 두 층 brick이다(36.6c절 BW5c — 동적 층이 없으면 정적 brick 하나).
                    const rocks::uint32 entry = voxel.pageTable[slot];
                    const rocks::uint32 layerBricks[2] = {
                        rocks::render::VoxelStaticBrickOf(entry),
                        rocks::render::VoxelDynamicBrickOf(entry)};
                    for (const rocks::uint32 brick : layerBricks) {
                        if (brick == rocks::render::VoxelNoBrick) {
                            continue;
                        }

                        const rocks::IntVec3 brickOrigin =
                            rocks::render::VoxelBrickOrigin(settings, brick);
                        for (rocks::uint32 index = 0; index < 4096; ++index) {
                            const rocks::IntVec3 cell(index % 16, (index / 16) % 16, index / 256);
                            const rocks::usize texel =
                                ((static_cast<rocks::usize>(brickOrigin.z + cell.z) * resolution +
                                  (brickOrigin.y + cell.y)) *
                                     resolution +
                                 (brickOrigin.x + cell.x));
                            if (voxel.atlas[texel * 4] == 0) {
                                continue;
                            }

                            const rocks::Vec3d expected =
                                rocks::render::BounceVoxelRadianceReference(
                                    source, material, voxel.directRadiance.View(),
                                    voxel.directRadiance.View(), level, page, brick, cell);
                            const double reference[3] = {expected.x, expected.y, expected.z};
                            bool same = true;
                            bool grew = false;
                            for (int channel = 0; channel < 3; ++channel) {
                                const double gpu =
                                    VoxelSceneHalfAt(voxel.radiance, texel * 4 + channel);
                                const double direct =
                                    VoxelSceneHalfAt(voxel.directRadiance, texel * 4 + channel);
                                const double error = rocks::math::Abs(gpu - reference[channel]);
                                largest = rocks::math::Max(largest, error);
                                same =
                                    same && error <= VoxelSceneRadianceAbsolute +
                                                         VoxelSceneRadianceRelative *
                                                             rocks::math::Abs(reference[channel]);
                                grew = grew || gpu > direct + VoxelSceneRadianceAbsolute;
                                dimmer += gpu < direct - VoxelSceneRadianceAbsolute ? 1u : 0u;
                            }

                            ++compared;
                            added += grew ? 1u : 0u;
                            if (!same) {
                                if (mismatches < VoxelScenePrinted) {
                                    printf("    %s scene V bounce level %u cell (%d, %d, %d): gpu "
                                           "(%.4f, %.4f, %.4f) expected (%.4f, %.4f, %.4f)\n",
                                           label, level, cell.x, cell.y, cell.z,
                                           VoxelSceneHalfAt(voxel.radiance, texel * 4),
                                           VoxelSceneHalfAt(voxel.radiance, texel * 4 + 1),
                                           VoxelSceneHalfAt(voxel.radiance, texel * 4 + 2),
                                           reference[0], reference[1], reference[2]);
                                }

                                ++mismatches;
                            }
                        }
                    }
                }
            }
        }
    }

    printf("    %s scene V voxel bounce: compared %u, added %u, dimmer channels %u, mismatches "
           "%u, largest %.4f\n",
           label, compared, added, dimmer, mismatches, largest);
    check(compared > 0 && mismatches <= static_cast<rocks::uint32>(
                                            compared * VoxelSceneRadianceMismatchFraction),
          "scene V voxel bounce matches the CPU propagation reference");
    check(dimmer == 0 && added >= minAdded, "scene V voxel bounce only adds indirect radiance");
}

void CheckVoxelSpecularScene(const char* label, const ShadingModelSceneReadback& reflections,
                             const ShadingModelSceneReadback* diffuseOnly,
                             ShadingModelSceneCheck check) noexcept {
    const VoxelSceneViewReadback& voxel = reflections.voxel[VoxelSceneDeferredPath];
    const rocks::IntVec2 size = reflections.size;
    const rocks::usize pixels = static_cast<rocks::usize>(size.x) * size.y;
    const rocks::usize colorBytes = pixels * 4 * sizeof(rocks::uint16);
    const bool ready =
        voxel.specular.Size() == pixels * 8 && voxel.directGBufferB.Size() == pixels * 4 &&
        voxel.directGBufferA.Size() == pixels * 4 &&
        voxel.directDepth.Size() == pixels * sizeof(float) && !voxel.radiance.IsEmpty() &&
        reflections.directDeferred.Size() == colorBytes &&
        reflections.directForward.Size() == colorBytes &&
        (diffuseOnly == nullptr || (diffuseOnly->directDeferred.Size() == colorBytes &&
                                    diffuseOnly->directForward.Size() == colorBytes));
    check(ready, "scene V reflection frames read back");
    if (!ready) {
        return;
    }

    rocks::Array<float> directional(voxel.radiance.GetAllocator());
    check(VoxelSceneBuildDirectional(reflections.voxelSettings, voxel, voxel.radiance, directional),
          "scene V reflection directional reference builds");
    const rocks::render::VoxelOpacitySource source{
        reflections.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, reflections.voxelSettings.levels),
        directional.View()};
    const rocks::render::RenderView& view = voxel.view;
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 hit = 0;
    double largest = 0.0;
    double brightest = 0.0;
    rocks::Array<double> references(voxel.specular.GetAllocator());
    if (!references.TryResize(pixels * 4)) {
        check(false, "scene V reflection reference allocates");
        return;
    }

    for (rocks::usize pixel = 0; pixel < pixels * 4; ++pixel) {
        references[pixel] = 0.0;
    }

    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
            const double deviceZ = VoxelSceneDepthAt(voxel.directDepth, pixel);
            if (!(deviceZ > 0.0)) {
                continue;
            }

            const rocks::Vec3d normal = VoxelSceneGBufferNormal(voxel.directGBufferA, pixel);
            const double lengthSquared = normal.LengthSquared();
            if (!(lengthSquared > 0.0)) {
                continue;
            }

            const double roughness = voxel.directGBufferB[pixel * 4 + 2] / 255.0;
            const rocks::Vec3d world =
                VoxelSceneTranslated(view, x + 0.5, y + 0.5, deviceZ) + view.cameraLocation;
            rocks::Vec3d light;
            const double alpha =
                rocks::render::TraceVoxelSpecular(source, voxel.radiance.View(), world,
                                                  normal * (1.0 / rocks::math::Sqrt(lengthSquared)),
                                                  view.cameraLocation, roughness, light);
            references[pixel * 4] = light.x;
            references[pixel * 4 + 1] = light.y;
            references[pixel * 4 + 2] = light.z;
            references[pixel * 4 + 3] = alpha;
            brightest = rocks::math::Max(
                brightest, rocks::math::Max(light.x, rocks::math::Max(light.y, light.z)));
        }
    }

    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        bool same = true;
        for (int channel = 0; channel < 4; ++channel) {
            const double gpu = VoxelSceneHalfAt(voxel.specular, pixel * 4 + channel);
            const double expected = references[pixel * 4 + channel];
            const double scale = channel == 3 ? 1.0 : brightest;
            const double error = rocks::math::Abs(gpu - expected);
            largest = rocks::math::Max(largest, channel == 3 ? 0.0 : error);
            same = same && error <= VoxelSceneIrradianceAbsoluteFraction * scale +
                                        VoxelSceneIrradianceRelative * rocks::math::Abs(expected);
        }

        ++compared;
        hit +=
            VoxelSceneHalfAt(voxel.specular, pixel * 4 + 3) > VoxelSceneIrradianceVisible ? 1u : 0u;
        if (!same) {
            if (mismatches < VoxelScenePrinted) {
                printf("    %s scene V reflection pixel %u: gpu (%.4f, %.4f, %.4f, %.4f) expected "
                       "(%.4f, %.4f, %.4f, %.4f)\n",
                       label, static_cast<unsigned>(pixel),
                       VoxelSceneHalfAt(voxel.specular, pixel * 4),
                       VoxelSceneHalfAt(voxel.specular, pixel * 4 + 1),
                       VoxelSceneHalfAt(voxel.specular, pixel * 4 + 2),
                       VoxelSceneHalfAt(voxel.specular, pixel * 4 + 3), references[pixel * 4],
                       references[pixel * 4 + 1], references[pixel * 4 + 2],
                       references[pixel * 4 + 3]);
            }

            ++mismatches;
        }
    }

    printf("    %s scene V reflection: compared %u, hit %u, mismatches %u, largest %.4f "
           "(brightest %.4f)\n",
           label, compared, hit, mismatches, largest, brightest);
    check(mismatches <= static_cast<rocks::uint32>(compared * VoxelSceneIrradianceMismatchFraction),
          "scene V reflection matches the CPU reflection cone reference");
    check(hit >= VoxelSceneMinIrradiancePixels, "scene V reflection cones hit enough pixels");
    if (diffuseOnly == nullptr) {
        return;
    }

    // 합성: Deferred는 반사 α가 있는 픽셀만, Forward+는 하나도 다르지 않다.
    rocks::uint32 changed = 0;
    rocks::uint32 strayChange = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        bool differs = false;
        for (int channel = 0; channel < 3; ++channel) {
            differs =
                differs ||
                rocks::math::Abs(
                    VoxelSceneHalfAt(reflections.directDeferred, pixel * 4 + channel) -
                    VoxelSceneHalfAt(diffuseOnly->directDeferred, pixel * 4 + channel)) > 1.0e-3;
        }

        changed += differs ? 1u : 0u;
        strayChange +=
            differs && !(VoxelSceneHalfAt(voxel.specular, pixel * 4 + 3) > 0.0) ? 1u : 0u;
    }

    const bool forwardSame = memcmp(reflections.directForward.Data(),
                                    diffuseOnly->directForward.Data(), colorBytes) == 0;
    printf("    %s scene V reflection composite: Deferred changed %u (without reflection %u), "
           "Forward+ same %s\n",
           label, changed, strayChange, forwardSame ? "yes" : "no");
    check(changed > 0 && strayChange == 0 && forwardSame,
          "scene V reflections change only Deferred pixels with a reflection hit");
}

void CheckVoxelSunShadowScene(const char* label, const ShadingModelSceneReadback& sunRun,
                              const ShadingModelSceneReadback& rayRun,
                              ShadingModelSceneCheck check) noexcept {
    const VoxelSceneViewReadback& voxel = sunRun.voxel[VoxelSceneDeferredPath];
    const VoxelSceneViewReadback& ray = rayRun.voxel[VoxelSceneDeferredPath];
    const rocks::render::VoxelConeTracingSettings& settings = sunRun.voxelSettings;
    check(voxel.sunShadowMap, "scene V sun shadow map run has placed sun maps");
    if (!voxel.sunShadowMap) {
        return;
    }

    // readback 그림자 atlas로 만든 CPU 주입과 대조한다(CheckVoxelRelightRadiance가 태양 자료를
    // 쓴다).
    CheckVoxelRelightRadiance(label, settings, voxel, VoxelSceneMinLitVoxels, check);
    const rocks::usize resolution = settings.brickPoolResolution;
    const rocks::usize texels = resolution * resolution * resolution;
    const rocks::Array<rocks::uint8>& injected =
        voxel.directRadiance.IsEmpty() ? voxel.radiance : voxel.directRadiance;
    const rocks::Array<rocks::uint8>& rayInjected =
        ray.directRadiance.IsEmpty() ? ray.radiance : ray.directRadiance;
    bool sameLayout = injected.Size() == texels * 8 && rayInjected.Size() == texels * 8 &&
                      voxel.atlas.Size() == texels * 4 && voxel.albedo.Size() == texels * 4 &&
                      voxel.normal.Size() == texels * 4 && voxel.emissive.Size() == texels * 8 &&
                      voxel.pageTable.Size() == ray.pageTable.Size() &&
                      voxel.sunLightIndex < voxel.lights.Size();
    for (rocks::usize index = 0; sameLayout && index < voxel.pageTable.Size(); ++index) {
        sameLayout = voxel.pageTable[index] == ray.pageTable[index];
    }

    for (rocks::uint32 level = 0; sameLayout && level < settings.levels; ++level) {
        sameLayout = voxel.origins[level] == ray.origins[level];
    }

    check(sameLayout, "scene V sun shadow map run has the voxel ray run's bricks");
    if (!sameLayout) {
        return;
    }

    const rocks::Span<const rocks::render::VoxelInjectLight> lights = voxel.lights.View();
    const rocks::render::VoxelOpacitySource source{
        settings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, settings.levels)};
    const rocks::render::VoxelMaterialSource material{voxel.albedo.View(), voxel.normal.View(),
                                                      voxel.emissive.View()};
    const rocks::render::VoxelSunShadowSource sun{
        voxel.sunDepth.View(), voxel.sunAtlasSize,
        rocks::Span<const rocks::render::VoxelSunLevel>(voxel.sunLevels, settings.levels),
        voxel.sunLightIndex};
    const rocks::Vec3d sunDirection = lights[voxel.sunLightIndex].direction;
    const rocks::int32 pages = static_cast<rocks::int32>(settings.pagesPerAxis);
    rocks::uint32 used = 0;
    rocks::uint32 differed = 0;
    rocks::uint32 sameLit = 0;
    rocks::uint32 sameMismatches = 0;
    double largest = 0.0;
    for (rocks::uint32 level = 0; level < settings.levels; ++level) {
        const rocks::IntVec3 origin = voxel.origins[level];
        const double voxelSize = rocks::render::VoxelSizeOfLevel(settings, level);
        const double pageSize = rocks::render::VoxelPageSizeOfLevel(settings, level);
        for (rocks::int32 z = 0; z < pages; ++z) {
            for (rocks::int32 y = 0; y < pages; ++y) {
                for (rocks::int32 x = 0; x < pages; ++x) {
                    const rocks::IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    const auto wrap = [pages](rocks::int32 value) noexcept {
                        const rocks::int32 r = value % pages;
                        return r < 0 ? r + pages : r;
                    };
                    const rocks::usize slot =
                        ((static_cast<rocks::usize>(level) * pages + wrap(page.z)) * pages +
                         wrap(page.y)) *
                            pages +
                        wrap(page.x);
                    const rocks::uint32 entry = voxel.pageTable[slot];
                    const rocks::uint32 layerBricks[2] = {
                        rocks::render::VoxelStaticBrickOf(entry),
                        rocks::render::VoxelDynamicBrickOf(entry)};
                    for (const rocks::uint32 brick : layerBricks) {
                        if (brick == rocks::render::VoxelNoBrick) {
                            continue;
                        }

                        const rocks::IntVec3 brickOrigin =
                            rocks::render::VoxelBrickOrigin(settings, brick);
                        for (rocks::uint32 index = 0; index < 4096; ++index) {
                            const rocks::IntVec3 cell(index % 16, (index / 16) % 16, index / 256);
                            const rocks::usize texel =
                                ((static_cast<rocks::usize>(brickOrigin.z + cell.z) * resolution +
                                  (brickOrigin.y + cell.y)) *
                                     resolution +
                                 (brickOrigin.x + cell.x));
                            if (voxel.atlas[texel * 4] == 0) {
                                continue;
                            }

                            // 맵을 쓴 voxel: 태양을 향한 방향 법선·깊이 축이 있고 맵 안이다.
                            const rocks::uint8* normalBytes = voxel.normal.Data() + texel * 4;
                            rocks::Vec3d normal(normalBytes[0] / 255.0 * 2.0 - 1.0,
                                                normalBytes[1] / 255.0 * 2.0 - 1.0,
                                                normalBytes[2] / 255.0 * 2.0 - 1.0);
                            const double length = normal.Length();
                            normal = length > 0.0 ? normal * (1.0 / length) : normal;
                            rocks::uint16 axisHalf = 0;
                            memcpy(&axisHalf, voxel.emissive.Data() + texel * 8 + 6,
                                   sizeof(axisHalf));
                            const double axisValue = rocks::Float16{axisHalf}.ToFloat();
                            const rocks::Vec3d position(
                                page.x * pageSize + (cell.x + 0.5) * voxelSize,
                                page.y * pageSize + (cell.y + 0.5) * voxelSize,
                                page.z * pageSize + (cell.z + 0.5) * voxelSize);
                            if (normalBytes[3] >= 128 && axisValue >= 0.0 &&
                                axisValue < rocks::render::VoxelSurfaceAxisNone &&
                                rocks::Dot(normal, sunDirection) > 0.0) {
                                const double visibility =
                                    rocks::render::VoxelSunVisibilityReference(
                                        sun, level, position, normal,
                                        static_cast<rocks::uint32>(axisValue),
                                        voxel.albedo[texel * 4 + 3] / 255.0, voxelSize);
                                used += visibility >= 0.0 ? 1u : 0u;
                            }

                            // 두 방식의 CPU 주입이 같은 voxel은 두 run의 GPU radiance가 같아야
                            // 한다.
                            const rocks::Vec3d expected =
                                rocks::render::InjectVoxelRadianceReference(
                                    source, material, lights, level, page, brick, cell, &sun);
                            const rocks::Vec3d rayExpected =
                                rocks::render::InjectVoxelRadianceReference(
                                    source, material, lights, level, page, brick, cell);
                            if (expected.x != rayExpected.x || expected.y != rayExpected.y ||
                                expected.z != rayExpected.z) {
                                ++differed;
                                continue;
                            }

                            const double brightest = rocks::math::Max(
                                expected.x, rocks::math::Max(expected.y, expected.z));
                            if (!(brightest > VoxelSceneLitRadiance)) {
                                continue;
                            }

                            ++sameLit;
                            rocks::uint16 mapped[4];
                            rocks::uint16 rayed[4];
                            memcpy(mapped, injected.Data() + texel * 8, sizeof(mapped));
                            memcpy(rayed, rayInjected.Data() + texel * 8, sizeof(rayed));
                            bool same = true;
                            for (int channel = 0; channel < 3; ++channel) {
                                const double a = rocks::Float16{mapped[channel]}.ToFloat();
                                const double b = rocks::Float16{rayed[channel]}.ToFloat();
                                const double error = rocks::math::Abs(a - b);
                                largest = rocks::math::Max(largest, error);
                                same = same && error <= VoxelSceneRadianceAbsolute +
                                                            VoxelSceneRadianceRelative *
                                                                rocks::math::Abs(b);
                            }

                            sameMismatches += same ? 0u : 1u;
                        }
                    }
                }
            }
        }
    }

    printf("    %s scene V sun shadow map: map-shaded voxels %u, differ from rays %u, same lit %u "
           "(mismatches against the ray run %u, largest %.4f)\n",
           label, used, differed, sameLit, sameMismatches, largest);
    check(used > 0, "scene V sun shadow map shades sun-facing voxels");
    check(sameLit > 0 && sameMismatches <= static_cast<rocks::uint32>(
                                               sameLit * VoxelSceneRadianceMismatchFraction),
          "scene V sun shadow map matches the voxel ray run where both see the same light");
}

void CheckVoxelDirectionalAtlas(const char* label, const ShadingModelSceneReadback& run,
                                ShadingModelSceneCheck check) noexcept {
    const VoxelSceneViewReadback& voxel = run.voxel[VoxelSceneDeferredPath];
    const rocks::render::VoxelConeTracingSettings& settings = run.voxelSettings;
    rocks::Array<float> reference(voxel.radiance.GetAllocator());
    const bool built = VoxelSceneBuildDirectional(settings, voxel, voxel.radiance, reference);
    const rocks::uint32 size = rocks::render::VoxelDirectionalRegionSize(settings);
    const rocks::uint32 oddSlabs = rocks::math::Max(1u, settings.levels / 2);
    const rocks::uint32 evenSlabs = rocks::math::Max(1u, (settings.levels - 1) / 2);
    const rocks::usize faceSlab = static_cast<rocks::usize>(size) * size * size;
    const bool ready = settings.directional && built && !reference.IsEmpty() &&
                       voxel.directionalOdd.Size() ==
                           faceSlab * rocks::render::VoxelDirectionalFaceCount * oddSlabs * 8 &&
                       voxel.directionalEven.Size() ==
                           faceSlab * rocks::render::VoxelDirectionalFaceCount * evenSlabs * 8;
    check(ready, "scene V directional atlases read back");
    if (!ready) {
        return;
    }

    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 covered = 0;
    double largest = 0.0;
    for (rocks::uint32 level = 1; level < settings.levels; ++level) {
        const bool odd = (level & 1u) != 0;
        const rocks::uint32 slab = odd ? (level - 1) / 2 : level / 2 - 1;
        const rocks::Array<rocks::uint8>& gpuBytes =
            odd ? voxel.directionalOdd : voxel.directionalEven;
        for (rocks::uint32 face = 0; face < rocks::render::VoxelDirectionalFaceCount; ++face) {
            for (rocks::uint32 z = 0; z < size; ++z) {
                for (rocks::uint32 y = 0; y < size; ++y) {
                    for (rocks::uint32 x = 0; x < size; ++x) {
                        const rocks::usize cpu = rocks::render::VoxelDirectionalIndex(
                                                     settings, level, face,
                                                     rocks::IntVec3(static_cast<rocks::int32>(x),
                                                                    static_cast<rocks::int32>(y),
                                                                    static_cast<rocks::int32>(z))) *
                                                 4;
                        const rocks::usize gpu =
                            ((static_cast<rocks::usize>(
                                  slab * rocks::render::VoxelDirectionalFaceCount + face) *
                                  size +
                              z) *
                                 size +
                             y) *
                                size +
                            x;
                        bool same = true;
                        for (rocks::usize channel = 0; channel < 4; ++channel) {
                            const double value = VoxelSceneHalfAt(gpuBytes, gpu * 4 + channel);
                            const double expected = reference[cpu + channel];
                            const double error = rocks::math::Abs(value - expected);
                            largest = rocks::math::Max(largest, error);
                            same = same && error <= VoxelSceneDirectionalAbsolute +
                                                        VoxelSceneDirectionalRelative *
                                                            rocks::math::Abs(expected);
                        }

                        ++compared;
                        covered += reference[cpu + 3] > 0.0f ? 1u : 0u;
                        mismatches += same ? 0u : 1u;
                    }
                }
            }
        }
    }

    printf("    %s scene V directional atlas: compared %u, covered %u, mismatches %u, largest "
           "%.4f\n",
           label, compared, covered, mismatches, largest);
    check(compared > 0 && covered > 0 &&
              mismatches <=
                  static_cast<rocks::uint32>(compared * VoxelSceneDirectionalMismatchFraction),
          "scene V directional atlas matches the CPU reduction");
}

void CheckVoxelIndirectComposite(const char* label, const ShadingModelSceneReadback& withGi,
                                 const ShadingModelSceneReadback& withoutGi,
                                 ShadingModelSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(withGi.size.x) * withGi.size.y;
    const rocks::usize colorBytes = pixels * 4 * sizeof(rocks::uint16);
    const bool ready = withGi.directDeferred.Size() == colorBytes &&
                       withoutGi.directDeferred.Size() == colorBytes &&
                       withGi.directForward.Size() == colorBytes &&
                       withoutGi.directForward.Size() == colorBytes &&
                       withGi.voxel[VoxelSceneForwardPath].irradiance.Size() == pixels * 8 &&
                       withGi.voxel[VoxelSceneDeferredPath].irradiance.Size() == pixels * 8;
    check(ready, "scene V composite frames read back");
    if (!ready) {
        return;
    }

    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const rocks::Array<rocks::uint8>& lit =
            path == VoxelSceneForwardPath ? withGi.directForward : withGi.directDeferred;
        const rocks::Array<rocks::uint8>& unlit =
            path == VoxelSceneForwardPath ? withoutGi.directForward : withoutGi.directDeferred;
        const rocks::Array<rocks::uint8>& irradiance = withGi.voxel[path].irradiance;
        rocks::uint32 brighter = 0;
        rocks::uint32 darker = 0;
        rocks::uint32 strayChange = 0;
        for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
            bool hasIrradiance = false;
            for (int channel = 0; channel < 3; ++channel) {
                hasIrradiance = hasIrradiance || VoxelSceneHalfAt(irradiance, pixel * 4 + channel) >
                                                     VoxelSceneIrradianceVisible;
            }

            double difference = 0.0;
            for (int channel = 0; channel < 3; ++channel) {
                difference =
                    rocks::math::Max(difference, VoxelSceneHalfAt(lit, pixel * 4 + channel) -
                                                     VoxelSceneHalfAt(unlit, pixel * 4 + channel));
                darker += VoxelSceneHalfAt(lit, pixel * 4 + channel) <
                                  VoxelSceneHalfAt(unlit, pixel * 4 + channel) - 1.0e-3
                              ? 1u
                              : 0u;
            }

            brighter += difference > VoxelSceneIrradianceVisible ? 1u : 0u;
            strayChange += !hasIrradiance && difference > VoxelSceneIrradianceVisible ? 1u : 0u;
        }

        printf("    %s scene V %s indirect diffuse: brighter %u, darker channels %u, changed "
               "without irradiance %u\n",
               label, names[path], brighter, darker, strayChange);
        check(brighter >= VoxelSceneMinIrradiancePixels && darker == 0 && strayChange == 0,
              "scene V adds voxel indirect diffuse only where irradiance exists");
    }
}

void CheckVoxelInjectionReuse(const char* label, const ShadingModelSceneReadback& run,
                              ShadingModelSceneCheck check) noexcept {
    printf("    %s scene V single bounce: direct frame injected levels 0x%x\n", label,
           run.voxelInjectedLevels);
    check(run.voxelSettings.bounces == 1, "scene V reuse run uses a single bounce");
    check(run.voxelInjectedLevels == 0,
          "scene V single bounce reuses the unchanged voxel radiance on the direct frame");
    CheckVoxelRadiance(label, run, run.voxel[VoxelSceneDeferredPath], check);
}

// 시간 필터 대조의 섞인 픽셀·새로 들어온 픽셀 하한과 V 허용이다.
constexpr rocks::uint32 VoxelSceneMinTemporalBlended = 10000;
constexpr rocks::uint32 VoxelSceneMinTemporalFresh = 50;

void CheckVoxelTemporalScene(const char* label, const ShadingModelSceneReadback& run,
                             ShadingModelSceneCheck check) noexcept {
    const rocks::IntVec2 size = run.size;
    const rocks::usize pixels = static_cast<rocks::usize>(size.x) * size.y;
    const VoxelSceneViewReadback& deferred = run.voxel[VoxelSceneDeferredPath];
    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const VoxelSceneViewReadback& voxel = run.voxel[path];
        const bool deferredPath = path == VoxelSceneDeferredPath;
        const bool ready =
            run.voxelPresent && voxel.irradiance.Size() == pixels * 8 &&
            voxel.specular.Size() == pixels * 8 &&
            voxel.temporalFirstLighting.Size() == pixels * 8 &&
            voxel.temporalFirstSpecular.Size() == pixels * 8 &&
            voxel.temporalFirstDepth.Size() == pixels * sizeof(float) &&
            voxel.directDepth.Size() == pixels * sizeof(float) && !deferred.radiance.IsEmpty() &&
            (!deferredPath || (deferred.directGBufferA.Size() == pixels * sizeof(rocks::uint32) &&
                               deferred.directGBufferB.Size() == pixels * 4));
        check(ready, "scene V temporal frames read back");
        if (!ready) {
            return;
        }

        const rocks::render::VoxelOpacitySource source{
            run.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
            rocks::Span<const rocks::IntVec3>(voxel.origins, run.voxelSettings.levels)};
        const rocks::render::RenderView& view = voxel.view;
        const double rotation = rocks::render::VoxelTemporalRotation(voxel.temporalFrame);
        const double blend = rocks::render::VoxelTemporalBlend;
        rocks::uint32 compared = 0;
        rocks::uint32 mismatches = 0;
        rocks::uint32 blended = 0;
        rocks::uint32 fresh = 0;
        double largest = 0.0;
        double brightest = 0.0;
        // 두 번 돈다(첫째는 가장 밝은 기대 — 절대 허용 기준).
        for (int pass = 0; pass < 2; ++pass) {
            for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y;
                 ++y) {
                for (rocks::int32 x = view.viewRectMin.x;
                     x < view.viewRectMin.x + view.renderSize.x; ++x) {
                    const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
                    const double deviceZ = VoxelSceneDepthAt(voxel.directDepth, pixel);
                    // 이번 값(CPU — 하늘·법선 0은 V 1·irradiance 0·반사 0)이다.
                    double current[8] = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0};
                    bool valid = false;
                    rocks::usize historyPixel = 0;
                    if (deviceZ > 0.0) {
                        const rocks::Vec3d normal =
                            deferredPath
                                ? VoxelSceneGBufferNormal(deferred.directGBufferA, pixel)
                                : VoxelSceneDepthNormal(view, voxel.directDepth, size, x, y);
                        const double lengthSquared = normal.LengthSquared();
                        const rocks::Vec3d world =
                            VoxelSceneTranslated(view, x + 0.5, y + 0.5, deviceZ) +
                            view.cameraLocation;
                        if (lengthSquared > 0.0) {
                            const rocks::Vec3d unit =
                                normal * (1.0 / rocks::math::Sqrt(lengthSquared));
                            rocks::Vec3d irradiance;
                            current[3] = rocks::render::TraceVoxelIrradiance(
                                source, deferred.radiance.View(), world, unit, irradiance,
                                rotation);
                            current[0] = irradiance.x;
                            current[1] = irradiance.y;
                            current[2] = irradiance.z;
                            if (deferredPath) {
                                rocks::Vec3d light;
                                current[7] = rocks::render::TraceVoxelSpecular(
                                    source, deferred.radiance.View(), world, unit,
                                    view.cameraLocation,
                                    deferred.directGBufferB[pixel * 4 + 2] / 255.0, light);
                                current[4] = light.x;
                                current[5] = light.y;
                                current[6] = light.z;
                            }
                        }

                        // 셰이더 VoxelTemporalHistoryTexel과 같은 재투영(nearest)이다.
                        const double ndcX =
                            (x + 0.5 - view.viewRectMin.x) / view.renderSize.x * 2.0 - 1.0;
                        const double ndcY =
                            1.0 - (y + 0.5 - view.viewRectMin.y) / view.renderSize.y * 2.0;
                        const rocks::Vec4d prevClip =
                            rocks::Vec4d(ndcX, ndcY, deviceZ, 1.0) * voxel.temporalClipToPrevClip;
                        if (prevClip.w > 0.0) {
                            const double prevX = prevClip.x / prevClip.w;
                            const double prevY = prevClip.y / prevClip.w;
                            const double prevZ = prevClip.z / prevClip.w;
                            const double texelX = rocks::math::Floor(
                                view.viewRectMin.x + (prevX * 0.5 + 0.5) * view.renderSize.x);
                            const double texelY = rocks::math::Floor(
                                view.viewRectMin.y + (0.5 - prevY * 0.5) * view.renderSize.y);
                            if (texelX >= view.viewRectMin.x && texelY >= view.viewRectMin.y &&
                                texelX < view.viewRectMin.x + view.renderSize.x &&
                                texelY < view.viewRectMin.y + view.renderSize.y) {
                                historyPixel = static_cast<rocks::usize>(texelY) * size.x +
                                               static_cast<rocks::usize>(texelX);
                                const double stored =
                                    VoxelSceneDepthAt(voxel.temporalFirstDepth, historyPixel);
                                valid =
                                    stored > 0.0 && rocks::math::Abs(stored - prevZ) <=
                                                        rocks::render::VoxelTemporalDepthTolerance *
                                                            rocks::math::Max(stored, prevZ);
                            }
                        }
                    }

                    double expected[8];
                    for (int channel = 0; channel < 8; ++channel) {
                        const rocks::Array<rocks::uint8>& history =
                            channel < 4 ? voxel.temporalFirstLighting : voxel.temporalFirstSpecular;
                        const double previous =
                            valid ? VoxelSceneHalfAt(history, historyPixel * 4 + (channel & 3))
                                  : 0.0;
                        expected[channel] = valid ? previous + (current[channel] - previous) * blend
                                                  : current[channel];
                    }

                    if (pass == 0) {
                        for (int channel = 0; channel < 8; ++channel) {
                            if ((channel & 3) != 3) {
                                brightest = rocks::math::Max(brightest, expected[channel]);
                            }
                        }

                        continue;
                    }

                    bool same = true;
                    const int channels = deferredPath ? 8 : 4;
                    for (int channel = 0; channel < channels; ++channel) {
                        const rocks::Array<rocks::uint8>& output =
                            channel < 4 ? voxel.irradiance : voxel.specular;
                        const double gpu = VoxelSceneHalfAt(output, pixel * 4 + (channel & 3));
                        const double error = rocks::math::Abs(gpu - expected[channel]);
                        const bool alpha = (channel & 3) == 3;
                        largest = rocks::math::Max(largest, alpha ? 0.0 : error);
                        same = same &&
                               (alpha ? error <= VoxelSceneTolerance
                                      : error <= VoxelSceneIrradianceAbsoluteFraction * brightest +
                                                     VoxelSceneIrradianceRelative *
                                                         rocks::math::Abs(expected[channel]));
                    }

                    ++compared;
                    blended += valid ? 1u : 0u;
                    fresh += !valid && deviceZ > 0.0 ? 1u : 0u;
                    if (!same) {
                        if (mismatches < VoxelScenePrinted) {
                            printf("    %s scene V %s temporal pixel (%d, %d)%s: gpu (%.4f, %.4f, "
                                   "%.4f, V %.4f) expected (%.4f, %.4f, %.4f, V %.4f)\n",
                                   label, names[path], x, y, valid ? " blended" : "",
                                   VoxelSceneHalfAt(voxel.irradiance, pixel * 4),
                                   VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + 1),
                                   VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + 2),
                                   VoxelSceneHalfAt(voxel.irradiance, pixel * 4 + 3), expected[0],
                                   expected[1], expected[2], expected[3]);
                        }

                        ++mismatches;
                    }
                }
            }
        }

        printf("    %s scene V %s temporal filter: frame %u, compared %u, blended %u, fresh %u, "
               "mismatches %u, largest %.4f (brightest %.4f)\n",
               label, names[path], voxel.temporalFrame, compared, blended, fresh, mismatches,
               largest, brightest);
        check(voxel.temporalFrame == 1, "scene V temporal second frame continues the history");
        check(compared > 0 && mismatches <= static_cast<rocks::uint32>(
                                                compared * VoxelSceneIrradianceMismatchFraction),
              "scene V temporal filter matches the reprojected CPU blend");
        check(blended >= VoxelSceneMinTemporalBlended && fresh >= VoxelSceneMinTemporalFresh,
              "scene V temporal filter blends reprojected pixels and keeps new ones");
    }
}

// 반투명 볼륨 대조의 빛을 받은 셀 하한과 판 합성의 밝아진 픽셀 하한, 판이 덮었다고 보는 색 차다.
constexpr rocks::uint32 VoxelSceneMinTranslucencyCells = 100;
constexpr rocks::uint32 VoxelSceneMinTranslucentPixels = 200;
constexpr double VoxelSceneSlabCoverage = 1.0e-3;

void CheckVoxelTranslucencyVolume(const char* label, const ShadingModelSceneReadback& volumeOn,
                                  const ShadingModelSceneReadback& volumeOff,
                                  const ShadingModelSceneReadback& withoutSlab,
                                  ShadingModelSceneCheck check) noexcept {
    const VoxelSceneViewReadback& voxel = volumeOn.voxel[VoxelSceneDeferredPath];
    const rocks::IntVec2 grid = voxel.translucencyGrid;
    const rocks::uint32 slices = rocks::render::VoxelTranslucencySliceCount;
    const rocks::usize cells = static_cast<rocks::usize>(grid.x) * slices * grid.y;
    const bool ready = cells != 0 && voxel.translucencyVolume.Size() == cells * 8 &&
                       !voxel.radiance.IsEmpty() &&
                       volumeOff.voxel[VoxelSceneDeferredPath].translucencyVolume.IsEmpty();
    check(ready, "scene V translucency volume frame reads back");
    if (!ready) {
        return;
    }

    const rocks::render::VoxelOpacitySource source{
        volumeOn.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
        rocks::Span<const rocks::IntVec3>(voxel.origins, volumeOn.voxelSettings.levels)};
    const rocks::render::RenderView& view = voxel.view;
    const double pixelSize = rocks::render::VoxelTranslucencyPixelSize;
    double brightest = 0.0;
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 lit = 0;
    double largest = 0.0;
    // 두 번 돈다(첫째는 가장 밝은 값 — 절대 허용 기준).
    for (int pass = 0; pass < 2; ++pass) {
        for (rocks::uint32 slice = 0; slice < slices; ++slice) {
            for (rocks::int32 y = 0; y < grid.y; ++y) {
                for (rocks::int32 x = 0; x < grid.x; ++x) {
                    // 셰이더 VoxelTranslucencyVolumeCell과 같은 셀 중심이다.
                    const double svX = view.viewRectMin.x + (x + 0.5) * pixelSize;
                    const double svY = view.viewRectMin.y + (y + 0.5) * pixelSize;
                    const double depth = rocks::render::VoxelTranslucencySliceDepth(slice + 0.5);
                    const rocks::Vec3d nearPoint = VoxelSceneTranslated(view, svX, svY, 1.0);
                    const rocks::Vec3d farPoint = VoxelSceneTranslated(view, svX, svY, 0.5);
                    const double nearDepth =
                        (rocks::Vec4d(nearPoint, 1.0) * view.translatedWorldToView).z;
                    const double farDepth =
                        (rocks::Vec4d(farPoint, 1.0) * view.translatedWorldToView).z;
                    const rocks::Vec3d translated =
                        nearPoint +
                        (farPoint - nearPoint) * ((depth - nearDepth) / (farDepth - nearDepth));
                    const rocks::Vec3d reference = rocks::render::TraceVoxelTranslucencyIrradiance(
                        source, voxel.radiance.View(), translated + view.cameraLocation);
                    const double values[3] = {reference.x, reference.y, reference.z};
                    if (pass == 0) {
                        for (const double value : values) {
                            brightest = rocks::math::Max(brightest, value);
                        }

                        continue;
                    }

                    const rocks::usize texel =
                        static_cast<rocks::usize>(y) * grid.x * slices + slice * grid.x + x;
                    bool same = true;
                    bool visible = false;
                    for (int channel = 0; channel < 3; ++channel) {
                        const double gpu =
                            VoxelSceneHalfAt(voxel.translucencyVolume, texel * 4 + channel);
                        const double error = rocks::math::Abs(gpu - values[channel]);
                        largest = rocks::math::Max(largest, error);
                        same = same && error <= VoxelSceneIrradianceAbsoluteFraction * brightest +
                                                    VoxelSceneIrradianceRelative *
                                                        rocks::math::Abs(values[channel]);
                        visible = visible || gpu > VoxelSceneIrradianceVisible;
                    }

                    ++compared;
                    lit += visible ? 1u : 0u;
                    if (!same) {
                        if (mismatches < VoxelScenePrinted) {
                            printf("    %s scene V translucency cell (%d, %d, %u): gpu (%.4f, "
                                   "%.4f, %.4f) expected (%.4f, %.4f, %.4f)\n",
                                   label, x, y, slice,
                                   VoxelSceneHalfAt(voxel.translucencyVolume, texel * 4),
                                   VoxelSceneHalfAt(voxel.translucencyVolume, texel * 4 + 1),
                                   VoxelSceneHalfAt(voxel.translucencyVolume, texel * 4 + 2),
                                   values[0], values[1], values[2]);
                        }

                        ++mismatches;
                    }
                }
            }
        }
    }

    printf("    %s scene V translucency volume: grid %d x %d x %u, compared %u, lit %u, "
           "mismatches %u, largest %.4f (brightest %.4f)\n",
           label, grid.x, grid.y, slices, compared, lit, mismatches, largest, brightest);
    check(compared == cells && mismatches <= static_cast<rocks::uint32>(
                                                 compared * VoxelSceneIrradianceMismatchFraction),
          "scene V translucency volume matches the CPU cone trace reference");
    check(lit >= VoxelSceneMinTranslucencyCells, "scene V translucency volume lights enough cells");

    // 합성: 볼륨 켬과 끔 run 차는 판이 덮은 픽셀(판 없는 run과 다른 픽셀) 안에서만, 밝아지기만
    // 한다.
    const rocks::usize pixels = static_cast<rocks::usize>(volumeOn.size.x) * volumeOn.size.y;
    const rocks::usize colorBytes = pixels * 4 * sizeof(rocks::uint16);
    const bool colorReady = volumeOn.directForward.Size() == colorBytes &&
                            volumeOn.directDeferred.Size() == colorBytes &&
                            volumeOff.directForward.Size() == colorBytes &&
                            volumeOff.directDeferred.Size() == colorBytes &&
                            withoutSlab.directForward.Size() == colorBytes &&
                            withoutSlab.directDeferred.Size() == colorBytes;
    check(colorReady, "scene V translucent composite frames read back");
    if (!colorReady) {
        return;
    }

    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const bool forward = path == VoxelSceneForwardPath;
        const rocks::Array<rocks::uint8>& on =
            forward ? volumeOn.directForward : volumeOn.directDeferred;
        const rocks::Array<rocks::uint8>& off =
            forward ? volumeOff.directForward : volumeOff.directDeferred;
        const rocks::Array<rocks::uint8>& background =
            forward ? withoutSlab.directForward : withoutSlab.directDeferred;
        rocks::uint32 brighter = 0;
        rocks::uint32 darker = 0;
        rocks::uint32 stray = 0;
        rocks::uint32 covered = 0;
        for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
            double difference = 0.0;
            double coverage = 0.0;
            for (int channel = 0; channel < 3; ++channel) {
                const double withVolume = VoxelSceneHalfAt(on, pixel * 4 + channel);
                const double withoutVolume = VoxelSceneHalfAt(off, pixel * 4 + channel);
                difference = rocks::math::Max(difference, withVolume - withoutVolume);
                darker += withVolume < withoutVolume - 1.0e-3 ? 1u : 0u;
                coverage = rocks::math::Max(
                    coverage, rocks::math::Abs(withoutVolume -
                                               VoxelSceneHalfAt(background, pixel * 4 + channel)));
            }

            const bool slab = coverage > VoxelSceneSlabCoverage;
            covered += slab ? 1u : 0u;
            brighter += difference > VoxelSceneIrradianceVisible ? 1u : 0u;
            stray += !slab && difference > VoxelSceneIrradianceVisible ? 1u : 0u;
        }

        printf("    %s scene V %s translucent voxel diffuse: slab pixels %u, brighter %u, darker "
               "channels %u, changed outside the slab %u\n",
               label, names[path], covered, brighter, darker, stray);
        check(brighter >= VoxelSceneMinTranslucentPixels && darker == 0 && stray == 0,
              "scene V adds translucent voxel diffuse only on the translucent slab");
    }
}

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
        // AO는 방향 opacity만 읽는다(radiance와 무관 — 36.6d절 BW5d).
        rocks::Array<float> directional(voxel.atlas.GetAllocator());
        check(VoxelSceneBuildDirectional(run.voxelSettings, voxel,
                                         run.voxel[VoxelSceneDeferredPath].radiance, directional),
              "scene V ambient occlusion directional reference builds");
        const rocks::render::VoxelOpacitySource source{
            run.voxelSettings, voxel.pageTable.View(), voxel.atlas.View(),
            rocks::Span<const rocks::IntVec3>(voxel.origins, run.voxelSettings.levels),
            directional.View()};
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

    CheckVoxelMaterialAtlases(label, run, run.voxel[VoxelSceneDeferredPath], check);
    CheckVoxelRadiance(label, run, run.voxel[VoxelSceneDeferredPath], check);
    if (run.voxelSettings.bounces >= 2) {
        CheckVoxelBounce(label, run.voxelSettings, run.voxel[VoxelSceneDeferredPath],
                         VoxelSceneMinLitVoxels, check);
    }
    CheckVoxelIrradiance(label, run, VoxelSceneForwardPath, check);
    CheckVoxelIrradiance(label, run, VoxelSceneDeferredPath, check);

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

namespace {

// 반 해상도 키우기(36.7.6절 VC8d)의 상수(셰이더 VoxelUpsample*)와 허용이다: 접평면 거리 허용(카메라
// 거리 비), 가장 작은 가중 합, 가시도 허용, 허용 밖 픽셀 비율 상한(가중 경계 반올림).
constexpr double VoxelScenePlaneTolerance = 0.02;
constexpr double VoxelSceneMinUpsampleWeight = 0.001;
constexpr double VoxelSceneHalfVisibilityTolerance = 0.02;
constexpr double VoxelSceneHalfMismatchFraction = 0.01;
constexpr rocks::uint32 VoxelSceneMinHalfChanged = 64;

// 셰이더 VoxelAmbientOcclusionUpsampleCompute와 같은 식으로 픽셀 (x, y — view 사각형 기준)의
// irradiance(rgb)와 V를 만든다. 추적한 texel 값은 화면 해상도 run의 대표 픽셀 값이다(시간 필터를
// 꺼 대표 자리는 (0, 0)).
void VoxelSceneUpsampleReference(const ShadingModelSceneReadback& full, rocks::uint32 path,
                                 rocks::int32 x, rocks::int32 y, double (&out)[4]) noexcept {
    const VoxelSceneViewReadback& voxel = full.voxel[path];
    const rocks::render::RenderView& view = voxel.view;
    const rocks::IntVec2 origin = view.viewRectMin;
    const auto pixelOf = [&](rocks::int32 px, rocks::int32 py) noexcept {
        return static_cast<rocks::usize>(origin.y + py) * full.size.x + (origin.x + px);
    };
    const auto normalAt = [&](rocks::int32 px, rocks::int32 py) noexcept {
        return path == VoxelSceneDeferredPath
                   ? VoxelSceneGBufferNormal(voxel.directGBufferA, pixelOf(px, py))
                   : VoxelSceneDepthNormal(view, voxel.directDepth, full.size, origin.x + px,
                                           origin.y + py);
    };
    const auto positionAt = [&](rocks::int32 px, rocks::int32 py, double z) noexcept {
        return VoxelSceneTranslated(view, origin.x + px + 0.5, origin.y + py + 0.5, z);
    };
    out[0] = out[1] = out[2] = 0.0;
    out[3] = 1.0;
    const double deviceZ = VoxelSceneDepthAt(voxel.directDepth, pixelOf(x, y));
    if (!(deviceZ > 0.0)) {
        return;
    }

    const rocks::Vec3d position = positionAt(x, y, deviceZ);
    const rocks::Vec3d raw = normalAt(x, y);
    const double rawLength = raw.Length();
    const rocks::Vec3d normal =
        rawLength > 0.0 ? raw * (1.0 / rawLength) : position * (-1.0 / position.Length());
    const double tolerance = VoxelScenePlaneTolerance * position.Length();
    const rocks::IntVec2 half = rocks::render::VoxelHalfTraceSize(view.renderSize);
    const double gridX = (x + 0.5) * 0.5 - 0.5;
    const double gridY = (y + 0.5) * 0.5 - 0.5;
    const rocks::int32 baseX = x > 0 ? (x - 1) / 2 : -1;
    const rocks::int32 baseY = y > 0 ? (y - 1) / 2 : -1;
    double sum[4] = {};
    double total = 0.0;
    double nearest = -1.0;
    rocks::usize nearestPixel = 0;
    for (rocks::int32 corner = 0; corner < 4; ++corner) {
        const rocks::int32 bitX = corner & 1;
        const rocks::int32 bitY = corner >> 1;
        const rocks::int32 texelX =
            rocks::math::Min(rocks::math::Max(baseX + bitX, 0), half.x - 1) * 2;
        const rocks::int32 texelY =
            rocks::math::Min(rocks::math::Max(baseY + bitY, 0), half.y - 1) * 2;
        const rocks::usize traced = pixelOf(texelX, texelY);
        const double texelZ = VoxelSceneDepthAt(voxel.directDepth, traced);
        if (!(texelZ > 0.0)) {
            continue;
        }

        const double plane =
            rocks::math::Abs(Dot(positionAt(texelX, texelY, texelZ) - position, normal));
        if (nearest < 0.0 || plane < nearest) {
            nearest = plane;
            nearestPixel = traced;
        }

        const double fractionX = gridX - baseX;
        const double fractionY = gridY - baseY;
        double weight = (bitX != 0 ? fractionX : 1.0 - fractionX) *
                        (bitY != 0 ? fractionY : 1.0 - fractionY) *
                        rocks::math::Max(1.0 - plane / tolerance, 0.0);
        if (path == VoxelSceneDeferredPath) {
            const rocks::Vec3d other = normalAt(texelX, texelY);
            const double facing = rocks::math::Max(
                Dot(normal, other) / rocks::math::Max(other.Length(), 1.0e-4), 0.0);
            const double limited = rocks::math::Min(facing, 1.0);
            weight *= limited * limited * limited * limited;
        }

        for (rocks::usize channel = 0; channel < 4; ++channel) {
            sum[channel] += weight * VoxelSceneHalfAt(voxel.irradiance, traced * 4 + channel);
        }

        total += weight;
    }

    for (rocks::usize channel = 0; channel < 4; ++channel) {
        if (total > VoxelSceneMinUpsampleWeight) {
            out[channel] = sum[channel] / total;
        } else if (nearest >= 0.0) {
            out[channel] = VoxelSceneHalfAt(voxel.irradiance, nearestPixel * 4 + channel);
        }
    }
}

} // namespace

void CheckVoxelHalfResolutionScene(const char* label, const ShadingModelSceneReadback& half,
                                   const ShadingModelSceneReadback& full,
                                   ShadingModelSceneCheck check) noexcept {
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const VoxelSceneViewReadback& traced = half.voxel[path];
        const VoxelSceneViewReadback& reference = full.voxel[path];
        const rocks::usize pixels = static_cast<rocks::usize>(full.size.x) * full.size.y;
        const bool ready = traced.irradiance.Size() == pixels * 8 &&
                           reference.irradiance.Size() == pixels * 8 &&
                           reference.directDepth.Size() == pixels * sizeof(float) &&
                           (path != VoxelSceneDeferredPath ||
                            reference.directGBufferA.Size() == pixels * sizeof(rocks::uint32));
        check(ready, "scene V half-resolution frame reads back");
        if (!ready) {
            continue;
        }

        const rocks::render::RenderView& view = reference.view;
        double brightest = 0.0;
        for (rocks::usize index = 0; index < pixels; ++index) {
            for (rocks::usize channel = 0; channel < 3; ++channel) {
                brightest = rocks::math::Max(
                    brightest, VoxelSceneHalfAt(reference.irradiance, index * 4 + channel));
            }
        }

        rocks::uint32 compared = 0;
        rocks::uint32 mismatches = 0;
        rocks::uint32 changed = 0;
        for (rocks::int32 y = 0; y < view.renderSize.y; ++y) {
            for (rocks::int32 x = 0; x < view.renderSize.x; ++x) {
                const rocks::usize pixel =
                    static_cast<rocks::usize>(view.viewRectMin.y + y) * full.size.x +
                    (view.viewRectMin.x + x);
                double expected[4];
                VoxelSceneUpsampleReference(full, path, x, y, expected);
                bool same = true;
                bool differs = false;
                for (rocks::usize channel = 0; channel < 4; ++channel) {
                    const double gpu = VoxelSceneHalfAt(traced.irradiance, pixel * 4 + channel);
                    const double tolerance =
                        channel == 3 ? VoxelSceneHalfVisibilityTolerance
                                     : VoxelSceneIrradianceAbsoluteFraction * brightest +
                                           VoxelSceneIrradianceRelative *
                                               rocks::math::Abs(expected[channel]);
                    same = same && rocks::math::Abs(gpu - expected[channel]) <= tolerance;
                    differs = differs ||
                              gpu != VoxelSceneHalfAt(reference.irradiance, pixel * 4 + channel);
                }

                ++compared;
                mismatches += same ? 0u : 1u;
                changed += differs ? 1u : 0u;
            }
        }

        printf("    %s scene V %s half resolution: compared %u, mismatches %u, changed %u\n", label,
               path == VoxelSceneDeferredPath ? "Deferred" : "Forward+", compared, mismatches,
               changed);
        check(compared > 0 && mismatches <= static_cast<rocks::uint32>(
                                                compared * VoxelSceneHalfMismatchFraction),
              "scene V half-resolution irradiance matches the upsample reference");
        check(changed >= VoxelSceneMinHalfChanged,
              "scene V half-resolution tracing changes interpolated pixels");
    }
}

} // namespace sandbox
