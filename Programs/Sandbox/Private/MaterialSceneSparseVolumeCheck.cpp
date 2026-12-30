#include "MaterialSceneSparseVolumeCheck.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeterogeneousVolume.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 장면 SVT(sparse volume texture 머티리얼 — Docs/Design/MaterialSystem 6.14절 11항)의 배치·CPU
// 참조·대조다.
namespace sandbox {

namespace {

const rocks::Vec3d SceneSvCenter(2100.0, 0.0, 0.0);
constexpr double SceneSvWorldHalf = 300.0;
constexpr double SceneSvLocalHalf = SparseVolumeSceneResolution * 0.5;
constexpr double SceneSvWorldPerLocal = SceneSvWorldHalf / SceneSvLocalHalf;
// step 계수다. 1이면 +X 광선의 표본이 page 경계(voxel 16의 배수)에 정확히 놓여, 반올림에 따라 표본
// 하나가 통째로 0이 되거나 값을 가진다. 0.93이면 고른 모든 광선의 표본이 경계에서 떨어진다(가장
// 가까운 표본이 약 0.012 voxel — 아래 최소 거리로 확인한다).
constexpr float SceneSvStepFactor = 0.93f;
// 참조가 받아들이는 표본과 page 경계의 최소 거리(voxel)다(광선 좌표의 float 오차보다 크다).
constexpr double SceneSvMinimumBoundaryDistance = 2.0e-3;
// 머티리얼 셋의 배율이다(소멸 = A.x × 이 값, 발광 = B.rgb × 이 값 — 1/local unit).
constexpr double SceneSvMaterialScale = 0.02;

// 원본 볼륨의 page 한 변 voxel 수와 볼륨 한 변 page 수다.
constexpr rocks::int32 SceneSvPage = 16;
constexpr rocks::int32 SceneSvPages = SparseVolumeSceneResolution / SceneSvPage;
// 원본 식의 분모다(density = 1 + x/64, emission = ((x+1)/64, (y+1)/64, (z+1)/64)).
constexpr double SceneSvValueScale = 1.0 / 64.0;
// 셰이더 Clamp 주소 모드의 uvw 상한이다(SparseVolumeTextureCommon.rsh).
constexpr double SceneSvMaximumUvw = 1.0 - 1.0 / 65536.0;
// 볼륨의 맨 위(root) mip이다.
constexpr rocks::int32 SceneSvRootMip = SparseVolumeSceneMipCount - 1;
constexpr int SceneSvAxes = 3;

// 견주는 픽셀의 가운데 거리(px)다. 볼륨 앞면의 투영 반 폭은 약 22 px이다. 가운데에 대해 대칭이
// 아니고(대칭인 잘못을 놓치지 않는다), 일부 광선은 볼륨 안에서 page 경계를 건넌다.
constexpr rocks::int32 SceneSvPixelOffsets[] = {-17, -13, -10, -5, 1, 6, 12, 17};
constexpr rocks::uint32 SceneSvPixelSide =
    sizeof(SceneSvPixelOffsets) / sizeof(SceneSvPixelOffsets[0]);
constexpr rocks::uint32 SceneSvPixelCount = SceneSvPixelSide * SceneSvPixelSide;
// 첫 page만 있는 프레임에서 빛나는 픽셀의 최소 수다(참조가 모두 0이면 아무것도 견주지 않는다).
constexpr rocks::uint32 SceneSvMinimumLitPixels = 4;
constexpr double SceneSvLitLevel = 1.0e-3;
// 일부러 틀린 참조가 허용 오차 밖이어야 하는 픽셀의 최소 수다. mip 0과 1은 page 경계 근처에서만
// 다르므로 따로 낮게 둔다.
constexpr rocks::uint32 SceneSvMinimumWrongPixels = SceneSvPixelCount / 2;
constexpr rocks::uint32 SceneSvMinimumMipPixels = SceneSvPixelCount / 8;

// CPU 참조 대조의 상대·절대 허용 오차다(하드웨어 보간 가중이 축마다 8 bit, 장면 색이 half).
constexpr double SceneSvRelativeTolerance = 1.0e-2;
constexpr double SceneSvAbsoluteTolerance = 1.0e-4;
// 두 run의 같음 허용 오차다. Parameter run은 tile 텍스처 배치가 달라 보간 가중이 1/256까지 다르다.
constexpr double SceneSvSameRelativeTolerance = 2.0e-3;
// reversed-Z 근평면 장치 깊이다.
constexpr double SceneSvNearDeviceDepth = 1.0;

// 원본 프레임이다(값은 파일 번호 — SceneBlocks_0001, _0003).
enum class SceneSvSource : rocks::uint8 {
    Checker,
    FirstPage
};

// SVT 표본 하나다(A.x, B.rgb).
struct SceneSvValue {
    double density = 0.0;
    double emission[SceneSvAxes] = {};

    void Add(const SceneSvValue& other, double weight) noexcept {
        density += other.density * weight;
        for (int axis = 0; axis < SceneSvAxes; ++axis) {
            emission[axis] += other.emission[axis] * weight;
        }
    }
};

// 참조가 읽는 방식이다. swap·shift는 참조 자체를 시험하는 일부러 틀린 표본이다.
struct SceneSvSampling {
    SceneSvSource source = SceneSvSource::Checker;
    // 요청 mip이다(정수부와 다음 mip을 소수부로 섞는다).
    double mip = 0.0;
    // 상주한 가장 낮은 mip이다. page가 있는지는 요청 mip에서 보고 값은 이 mip에서 읽는다.
    rocks::int32 residentMip = 0;
    int swapA = 0;
    int swapB = 0;
    rocks::int32 shift[SceneSvAxes] = {};
};

struct SceneSvMarch {
    rocks::Vec3d radiance;
    // 모든 표본에서 page 경계까지의 가장 짧은 거리(voxel)다.
    double boundaryDistance = 0.0;
    bool hit = false;
};

bool SceneSvPagePresent(SceneSvSource source, const rocks::int32 (&page)[SceneSvAxes],
                        rocks::int32 mip) noexcept {
    if (mip == 0) {
        for (const rocks::int32 value : page) {
            if (value < 0 || value >= SceneSvPages) {
                return false;
            }
        }

        const rocks::int32 sum = page[0] + page[1] + page[2];
        return source == SceneSvSource::Checker ? sum % 2 == 0 : sum == 0;
    }

    for (rocks::int32 child = 0; child < 8; ++child) {
        const rocks::int32 below[SceneSvAxes] = {page[0] * 2 + (child & 1),
                                                 page[1] * 2 + ((child >> 1) & 1),
                                                 page[2] * 2 + ((child >> 2) & 1)};
        if (SceneSvPagePresent(source, below, mip - 1)) {
            return true;
        }
    }

    return false;
}

// mip의 voxel 값이다. 위 mip은 아래 여덟의 평균이고 없는 page의 voxel은 0이다.
SceneSvValue SceneSvVoxel(SceneSvSource source, const rocks::int32 (&voxel)[SceneSvAxes],
                          rocks::int32 mip) noexcept {
    SceneSvValue result;
    if (mip == 0) {
        const rocks::int32 page[SceneSvAxes] = {voxel[0] / SceneSvPage, voxel[1] / SceneSvPage,
                                                voxel[2] / SceneSvPage};
        if (SceneSvPagePresent(source, page, 0)) {
            result.density = 1.0 + voxel[0] * SceneSvValueScale;
            for (int axis = 0; axis < SceneSvAxes; ++axis) {
                result.emission[axis] = (voxel[axis] + 1) * SceneSvValueScale;
            }
        }

        return result;
    }

    for (rocks::int32 child = 0; child < 8; ++child) {
        const rocks::int32 below[SceneSvAxes] = {voxel[0] * 2 + (child & 1),
                                                 voxel[1] * 2 + ((child >> 1) & 1),
                                                 voxel[2] * 2 + ((child >> 2) & 1)};
        result.Add(SceneSvVoxel(source, below, mip - 1), 1.0 / 8.0);
    }

    return result;
}

// 정수 mip 하나의 표본이다. voxel은 mip 0 voxel 좌표다.
SceneSvValue SceneSvSampleMip(const SceneSvSampling& sampling, const double (&voxel)[SceneSvAxes],
                              rocks::int32 mip) noexcept {
    double uvw[SceneSvAxes] = {};
    rocks::int32 page[SceneSvAxes] = {};
    const rocks::int32 side = SparseVolumeSceneResolution >> mip;
    for (int axis = 0; axis < SceneSvAxes; ++axis) {
        uvw[axis] =
            rocks::math::Clamp(voxel[axis] / SparseVolumeSceneResolution, 0.0, SceneSvMaximumUvw);
        page[axis] = static_cast<rocks::int32>(uvw[axis] * side) / SceneSvPage;
    }

    SceneSvValue result;
    if (!SceneSvPagePresent(sampling.source, page, mip)) {
        return result;
    }

    const rocks::int32 resident = rocks::math::Max(mip, sampling.residentMip);
    const rocks::int32 residentSide = SparseVolumeSceneResolution >> resident;
    rocks::int32 base[SceneSvAxes] = {};
    double fraction[SceneSvAxes] = {};
    for (int axis = 0; axis < SceneSvAxes; ++axis) {
        const double position = uvw[axis] * residentSide - 0.5;
        base[axis] = static_cast<rocks::int32>(floor(position));
        fraction[axis] = position - base[axis];
    }

    for (int corner = 0; corner < 8; ++corner) {
        rocks::int32 coordinate[SceneSvAxes] = {};
        double weight = 1.0;
        for (int axis = 0; axis < SceneSvAxes; ++axis) {
            const int upper = (corner >> axis) & 1;
            coordinate[axis] = rocks::math::Clamp(base[axis] + upper, 0, residentSide - 1);
            weight *= upper != 0 ? fraction[axis] : 1.0 - fraction[axis];
        }

        result.Add(SceneSvVoxel(sampling.source, coordinate, resident), weight);
    }

    return result;
}

SceneSvValue SceneSvSample(const SceneSvSampling& sampling,
                           const double (&voxel)[SceneSvAxes]) noexcept {
    double position[SceneSvAxes] = {};
    for (int axis = 0; axis < SceneSvAxes; ++axis) {
        position[axis] = voxel[axis] + sampling.shift[axis];
    }

    const double swapped = position[sampling.swapA];
    position[sampling.swapA] = position[sampling.swapB];
    position[sampling.swapB] = swapped;
    const rocks::int32 lower = static_cast<rocks::int32>(sampling.mip);
    const double blend = sampling.mip - lower;
    SceneSvValue result;
    result.Add(SceneSvSampleMip(sampling, position, lower), 1.0 - blend);
    if (blend > 0.0) {
        result.Add(SceneSvSampleMip(sampling, position, lower + 1), blend);
    }

    return result;
}

// 픽셀 중심의 카메라 광선 방향이다(AA 없음 — jitter 0).
rocks::Vec3d SceneSvRay(const rocks::render::RenderView& view, rocks::IntVec2 pixel) noexcept {
    const double ndcX = (pixel.x + 0.5) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (pixel.y + 0.5) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneSvNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 셰이더와 같은 단계 적분이다(local 공간 — 배율이 고르니 방향은 world와 같다). 상수 매질만 받는
// EvaluateHeterogeneousVolumeBox 대신 표본마다 SVT 참조를 읽는다.
SceneSvMarch SceneSvExpected(const rocks::render::RenderView& view, rocks::IntVec2 pixel,
                             const SceneSvSampling& sampling) noexcept {
    const rocks::Vec3d ray = SceneSvRay(view, pixel);
    const rocks::Vec3d origin = (view.cameraLocation - SceneSvCenter) / SceneSvWorldPerLocal;
    const rocks::Vec3 localOrigin(static_cast<float>(origin.x), static_cast<float>(origin.y),
                                  static_cast<float>(origin.z));
    const rocks::Vec3 direction(static_cast<float>(ray.x), static_cast<float>(ray.y),
                                static_cast<float>(ray.z));
    const float half = static_cast<float>(SceneSvLocalHalf);
    const rocks::Vec3 extent(half, half, half);
    const rocks::render::HeterogeneousVolumeHit hit =
        rocks::render::IntersectHeterogeneousVolumeBox(localOrigin, direction,
                                                       rocks::Vec3(0.0f, 0.0f, 0.0f), extent);
    SceneSvMarch result;
    result.hit = hit.hit;
    if (!hit.hit) {
        return result;
    }

    const rocks::render::HeterogeneousVolumeSettings settings;
    const rocks::IntVec3 resolution(SparseVolumeSceneResolution, SparseVolumeSceneResolution,
                                    SparseVolumeSceneResolution);
    const float stepSize = rocks::render::HeterogeneousVolumeStepSize(
        direction, settings.stepSize, SceneSvStepFactor, extent, resolution);
    const rocks::render::HeterogeneousVolumeSteps steps =
        rocks::render::HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, stepSize, extent,
                                                    settings.maxStepCount);
    double radiance[SceneSvAxes] = {};
    double transmittance = 1.0;
    result.boundaryDistance = SceneSvPage;
    for (rocks::uint32 step = 0; step < steps.count; ++step) {
        const double t = hit.tMin + static_cast<double>(steps.stepSize) * step;
        const double length = step == steps.count - 1 ? hit.tMax - t : steps.stepSize;
        const rocks::Vec3d local = origin + ray * t;
        const double voxel[SceneSvAxes] = {local.x + SceneSvLocalHalf, local.y + SceneSvLocalHalf,
                                           local.z + SceneSvLocalHalf};
        for (const double value : voxel) {
            for (rocks::int32 boundary = 1; boundary < SceneSvPages; ++boundary) {
                result.boundaryDistance = rocks::math::Min(
                    result.boundaryDistance, rocks::math::Abs(value - boundary * SceneSvPage));
            }
        }

        const SceneSvValue value = SceneSvSample(sampling, voxel);
        for (int axis = 0; axis < SceneSvAxes; ++axis) {
            radiance[axis] += value.emission[axis] * SceneSvMaterialScale * length * transmittance;
        }

        transmittance *= exp(-value.density * SceneSvMaterialScale * length);
    }

    result.radiance = rocks::Vec3d(radiance[0], radiance[1], radiance[2]) * view.preExposure;
    return result;
}

rocks::Vec3d SceneSvPixel(const SparseVolumeSceneReadback& run, rocks::IntVec2 pixel) noexcept {
    constexpr rocks::usize Channels = 4;
    const rocks::usize texel = static_cast<rocks::usize>(pixel.y) * run.size.x + pixel.x;
    rocks::uint16 half[Channels] = {};
    memcpy(half, run.color.Data() + texel * sizeof(half), sizeof(half));
    return rocks::Vec3d(rocks::Float16{half[0]}.ToFloat(), rocks::Float16{half[1]}.ToFloat(),
                        rocks::Float16{half[2]}.ToFloat());
}

bool SceneSvNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected,
                 double relative) noexcept {
    const double a[SceneSvAxes] = {actual.x, actual.y, actual.z};
    const double e[SceneSvAxes] = {expected.x, expected.y, expected.z};
    for (int channel = 0; channel < SceneSvAxes; ++channel) {
        // NaN도 거짓이 되게 "안에 있다"로 묻는다.
        if (!(rocks::math::Abs(a[channel] - e[channel]) <=
              SceneSvAbsoluteTolerance + relative * rocks::math::Abs(e[channel]))) {
            return false;
        }
    }

    return true;
}

rocks::IntVec2 SceneSvPixelAt(rocks::uint32 index) noexcept {
    constexpr rocks::int32 Center = SparseVolumeSceneSize / 2;
    return rocks::IntVec2(Center + SceneSvPixelOffsets[index % SceneSvPixelSide],
                          Center + SceneSvPixelOffsets[index / SceneSvPixelSide]);
}

// 고른 픽셀 모두의 참조다.
struct SceneSvImage {
    SceneSvMarch pixels[SceneSvPixelCount];
};

void SceneSvFill(const rocks::render::RenderView& view, const SceneSvSampling& sampling,
                 SceneSvImage& image) noexcept {
    for (rocks::uint32 index = 0; index < SceneSvPixelCount; ++index) {
        image.pixels[index] = SceneSvExpected(view, SceneSvPixelAt(index), sampling);
    }
}

// 두 참조가 허용 오차 밖인 픽셀 수다.
rocks::uint32 SceneSvDifferent(const SceneSvImage& actual, const SceneSvImage& expected) noexcept {
    rocks::uint32 count = 0;
    for (rocks::uint32 index = 0; index < SceneSvPixelCount; ++index) {
        count += SceneSvNear(actual.pixels[index].radiance, expected.pixels[index].radiance,
                             SceneSvRelativeTolerance)
                     ? 0u
                     : 1u;
    }

    return count;
}

void SceneSvCompare(const SparseVolumeSceneReadback& run, const SceneSvImage& expected,
                    SparseVolumeSceneCheck check) noexcept {
    char what[160];
    rocks::uint32 wrong = 0;
    for (rocks::uint32 index = 0; index < SceneSvPixelCount; ++index) {
        const rocks::IntVec2 pixel = SceneSvPixelAt(index);
        const rocks::Vec3d actual = SceneSvPixel(run, pixel);
        const rocks::Vec3d reference = expected.pixels[index].radiance;
        if (SceneSvNear(actual, reference, SceneSvRelativeTolerance)) {
            continue;
        }

        // 첫 어긋난 픽셀만 값을 남긴다.
        if (wrong == 0) {
            printf("    scene SVT %s pixel (%d, %d): (%.5f, %.5f, %.5f), expected (%.5f, %.5f, "
                   "%.5f)\n",
                   SparseVolumeSceneModeName(run.mode), pixel.x, pixel.y, actual.x, actual.y,
                   actual.z, reference.x, reference.y, reference.z);
        }

        ++wrong;
    }

    snprintf(what, sizeof(what), "scene SVT %s matches the CPU reference (%u of %u pixels differ)",
             SparseVolumeSceneModeName(run.mode), wrong, SceneSvPixelCount);
    // 통과해도 장면이 돌았고 무엇을 비교했는지 로그에 남긴다.
    printf("    %s\n", what);
    check(wrong == 0, what);
}

void SceneSvCompareRuns(const SparseVolumeSceneReadback& run,
                        const SparseVolumeSceneReadback& reference,
                        SparseVolumeSceneCheck check) noexcept {
    char what[160];
    rocks::uint32 wrong = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::IntVec2 pixel(x, y);
            wrong += SceneSvNear(SceneSvPixel(run, pixel), SceneSvPixel(reference, pixel),
                                 SceneSvSameRelativeTolerance)
                         ? 0u
                         : 1u;
        }
    }

    snprintf(what, sizeof(what), "scene SVT %s draws the same image as %s (%u pixels differ)",
             SparseVolumeSceneModeName(run.mode), SparseVolumeSceneModeName(reference.mode), wrong);
    printf("    %s\n", what);
    check(wrong == 0, what);
}

// 볼륨 없는 run의 모든 픽셀이 0인가다.
void SceneSvCheckBackground(const SparseVolumeSceneReadback& none,
                            SparseVolumeSceneCheck check) noexcept {
    bool black = true;
    for (rocks::int32 y = 0; y < none.size.y; ++y) {
        for (rocks::int32 x = 0; x < none.size.x; ++x) {
            black =
                black && SceneSvNear(SceneSvPixel(none, rocks::IntVec2(x, y)), rocks::Vec3d(), 0.0);
        }
    }

    check(black, "scene SVT background is black without the volume");
}

// 일부러 틀린 참조가 맞는 참조와 허용 오차 밖인지 본다.
void SceneSvCheckReference(const rocks::render::RenderView& view, const SceneSvImage& checker,
                           const SceneSvImage& halfMip, const SceneSvImage& rootOnly,
                           SparseVolumeSceneCheck check) noexcept {
    char what[160];
    SceneSvImage wrong;
    for (int axis = 0; axis < SceneSvAxes; ++axis) {
        SceneSvSampling swapped;
        swapped.swapA = axis;
        swapped.swapB = (axis + 1) % SceneSvAxes;
        SceneSvFill(view, swapped, wrong);
        snprintf(what, sizeof(what), "scene SVT reference tells axes %d and %d apart",
                 swapped.swapA, swapped.swapB);
        check(SceneSvDifferent(wrong, checker) >= SceneSvMinimumWrongPixels, what);

        SceneSvSampling shifted;
        shifted.shift[axis] = 1;
        SceneSvFill(view, shifted, wrong);
        snprintf(what, sizeof(what), "scene SVT reference sees a shift of one voxel on axis %d",
                 axis);
        check(SceneSvDifferent(wrong, checker) >= SceneSvMinimumWrongPixels, what);
    }

    check(SceneSvDifferent(checker, halfMip) >= SceneSvMinimumMipPixels,
          "scene SVT reference tells mip 0 from the blend of mips 0 and 1");
    check(SceneSvDifferent(checker, rootOnly) >= SceneSvMinimumWrongPixels,
          "scene SVT reference tells mip 0 from the root mip");
}

} // namespace

const char* SparseVolumeSceneModeName(SparseVolumeSceneMode mode) noexcept {
    switch (mode) {
    case SparseVolumeSceneMode::NoVolume:
        return "NoVolume";
    case SparseVolumeSceneMode::Checker:
        return "Checker";
    case SparseVolumeSceneMode::EmptyFrame:
        return "EmptyFrame";
    case SparseVolumeSceneMode::FirstPage:
        return "FirstPage";
    case SparseVolumeSceneMode::PastEnd:
        return "PastEnd";
    case SparseVolumeSceneMode::HalfMip:
        return "HalfMip";
    case SparseVolumeSceneMode::Parameter:
        return "Parameter";
    case SparseVolumeSceneMode::RootOnly:
        return "RootOnly";
    case SparseVolumeSceneMode::Count:
        break;
    }

    return "Unknown";
}

rocks::int32 SparseVolumeSceneFrame(SparseVolumeSceneMode mode) noexcept {
    switch (mode) {
    case SparseVolumeSceneMode::EmptyFrame:
        return 1;
    case SparseVolumeSceneMode::FirstPage:
        return 2;
    case SparseVolumeSceneMode::PastEnd:
        return 3;
    default:
        return 0;
    }
}

rocks::render::RenderHeterogeneousVolumeDesc
SparseVolumeSceneVolume(rocks::render::RenderMaterialId material,
                        SparseVolumeSceneMode mode) noexcept {
    rocks::render::RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld = rocks::Mat4d::Scale(rocks::Vec3d(SceneSvWorldPerLocal, SceneSvWorldPerLocal,
                                                         SceneSvWorldPerLocal)) *
                        rocks::Mat4d::Translation(SceneSvCenter);
    const float half = static_cast<float>(SceneSvLocalHalf);
    desc.localBoundsOrigin = rocks::Vec3(0.0f, 0.0f, 0.0f);
    desc.localBoundsExtent = rocks::Vec3(half, half, half);
    desc.voxelResolution = rocks::IntVec3(SparseVolumeSceneResolution, SparseVolumeSceneResolution,
                                          SparseVolumeSceneResolution);
    desc.pivotAtCentroid = true;
    desc.minimumVoxelSize = static_cast<float>(SceneSvWorldPerLocal);
    desc.stepFactor = SceneSvStepFactor;
    desc.sparseVolumeTextureFrame = SparseVolumeSceneFrame(mode);
    desc.material = material;
    return desc;
}

void CheckSparseVolumeScene(const rocks::Array<SparseVolumeSceneReadback>& runs,
                            SparseVolumeSceneCheck check) noexcept {
    bool present = runs.Size() == SparseVolumeSceneRunCount;
    for (rocks::usize index = 0; index < runs.Size(); ++index) {
        present =
            present && runs[index].present && static_cast<rocks::usize>(runs[index].mode) == index;
    }

    check(present, "scene SVT runs read back");
    if (!present) {
        return;
    }

    const auto runOf = [&runs](SparseVolumeSceneMode mode) noexcept -> const auto& {
        return runs[static_cast<rocks::usize>(mode)];
    };

    const rocks::render::RenderView& view = runOf(SparseVolumeSceneMode::Checker).view;
    SceneSvSampling sampling;
    SceneSvImage checker;
    SceneSvFill(view, sampling, checker);
    sampling.source = SceneSvSource::FirstPage;
    SceneSvImage firstPage;
    SceneSvFill(view, sampling, firstPage);
    sampling = SceneSvSampling{};
    sampling.mip = 0.5;
    SceneSvImage halfMip;
    SceneSvFill(view, sampling, halfMip);
    sampling = SceneSvSampling{};
    sampling.residentMip = SceneSvRootMip;
    SceneSvImage rootOnly;
    SceneSvFill(view, sampling, rootOnly);

    // 고른 광선이 모두 볼륨을 지나고 표본이 page 경계에 걸리지 않는가다. 걸리면 GPU와 CPU의 반올림
    // 차이로 표본 하나가 달라지므로 픽셀이나 step 계수를 다시 골라야 한다.
    rocks::uint32 unusable = 0;
    rocks::uint32 lit = 0;
    for (rocks::uint32 index = 0; index < SceneSvPixelCount; ++index) {
        const SceneSvMarch& pixel = checker.pixels[index];
        unusable += pixel.hit && pixel.boundaryDistance > SceneSvMinimumBoundaryDistance ? 0u : 1u;
        lit += firstPage.pixels[index].radiance.Length() > SceneSvLitLevel ? 1u : 0u;
    }

    check(unusable == 0, "scene SVT rays cross the volume without a sample on a page boundary");
    check(lit >= SceneSvMinimumLitPixels, "scene SVT pixels see the only page of the third frame");
    SceneSvCheckReference(view, checker, halfMip, rootOnly, check);

    const SparseVolumeSceneReadback& none = runOf(SparseVolumeSceneMode::NoVolume);
    SceneSvCheckBackground(none, check);
    SceneSvCompare(runOf(SparseVolumeSceneMode::Checker), checker, check);
    SceneSvCompare(runOf(SparseVolumeSceneMode::FirstPage), firstPage, check);
    SceneSvCompare(runOf(SparseVolumeSceneMode::HalfMip), halfMip, check);
    SceneSvCompare(runOf(SparseVolumeSceneMode::RootOnly), rootOnly, check);
    SceneSvCompareRuns(runOf(SparseVolumeSceneMode::EmptyFrame), none, check);
    SceneSvCompareRuns(runOf(SparseVolumeSceneMode::PastEnd), none, check);
    SceneSvCompareRuns(runOf(SparseVolumeSceneMode::Parameter),
                       runOf(SparseVolumeSceneMode::Checker), check);
}

} // namespace sandbox
