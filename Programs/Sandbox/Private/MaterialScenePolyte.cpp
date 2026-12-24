#include "MaterialScenePolyte.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// 두 삼각형의 경계가 1/256 픽셀까지 달라 가장자리 픽셀은 한쪽에만 있을 수 있다.
constexpr double MaxEdgeRatio = 0.02;
// 값이 크게 다른 픽셀이다. 섹션의 경계와 가장자리에서만 난다.
constexpr double OutlierRatio = 0.02;
// motion vector offset이 가리키는 자리도 가장자리일 수 있다.
constexpr double VelocityOutlierRatio = 0.04;
// 왼쪽 구의 한 프레임 이동(cm)이다.
constexpr double SceneMoveStep = 4.0;
constexpr float SceneFrameTime = 0.1f;
// 한쪽만 velocity를 쓴 픽셀의 차이다.
constexpr double MissingVelocity = 10.0;

// 값 하나(또는 셋)의 견주는 방법이다.
struct ValueRule {
    const char* what = "";
    // 이보다 큰 차이는 outlierRatio만큼의 픽셀에서만 난다.
    double outlier = 0.0;
    // outlier를 넘지 않은 픽셀의 평균이다.
    double mean = 0.0;
    double outlierRatio = OutlierRatio;
};

enum class PolyteSceneValue : uint8 {
    Normal,
    Material,
    BaseColor,
    Emissive,
    Velocity,
    VelocityFlags,
    Count
};

constexpr uint32 PolyteSceneValueCount = static_cast<uint32>(PolyteSceneValue::Count);

// 법선은 두 쪽의 저장 정밀도(8 bit)가 다르다. 자체발광은 화면 미분이라 한쪽이 앞쪽 픽셀, 다른 쪽이
// 2 × 2 묶음의 차이다. velocity는 화면 UV의 이동과 깊이 비다.
constexpr ValueRule ValueRules[PolyteSceneValueCount] = {
    {"scene PY Polyte writes the normals of the ordinary mesh", 0.03, 0.006},
    {"scene PY Polyte writes the material values of the ordinary mesh", 0.02, 0.004},
    {"scene PY Polyte writes the base color of the ordinary mesh", 0.03, 0.005},
    {"scene PY Polyte writes the emissive derivatives of the ordinary mesh", 0.05, 0.01},
    {"scene PY Polyte writes the velocity of the ordinary mesh", 0.001, 0.0002,
     VelocityOutlierRatio},
    {"scene PY Polyte writes the velocity flags of the ordinary mesh", 0.5, 0.001}};

struct ValueSum {
    double total = 0.0;
    double largest = 0.0;
    uint32 outliers = 0;
};

double ByteOf(const Array<uint8>& image, usize index) noexcept {
    return static_cast<double>(image[index]) / 255.0;
}

Vec3d ByteColor(const Array<uint8>& image, usize pixel) noexcept {
    return Vec3d(ByteOf(image, pixel * 4), ByteOf(image, pixel * 4 + 1),
                 ByteOf(image, pixel * 4 + 2));
}

Vec3d PackedNormal(const Array<uint8>& image, usize pixel) noexcept {
    uint32 word = 0;
    platform::MemoryCopy(&word, image.Data() + pixel * sizeof(word), sizeof(word));
    constexpr uint32 Mask = 1023u;
    return Vec3d(static_cast<double>(word & Mask), static_cast<double>((word >> 10) & Mask),
                 static_cast<double>((word >> 20) & Mask)) /
           static_cast<double>(Mask);
}

double HalfOf(const Array<uint8>& image, usize pixel, usize channel) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half, image.Data() + (pixel * 4 + channel) * sizeof(half), sizeof(half));
    return static_cast<double>(platform::PlatformMath::HalfToFloat(half));
}

Vec3d HalfColor(const Array<uint8>& image, usize pixel) noexcept {
    return Vec3d(HalfOf(image, pixel, 0), HalfOf(image, pixel, 1), HalfOf(image, pixel, 2));
}

bool WritesVelocityAt(const PolyteSceneImages& images, usize pixel) noexcept {
    return HalfOf(images.velocity, pixel, 0) <
           static_cast<double>(render::RendererVelocityNotWrittenMarker);
}

Vec3d ValueOf(const PolyteSceneImages& images, PolyteSceneValue value, usize pixel) noexcept {
    switch (value) {
    case PolyteSceneValue::Normal:
        return PackedNormal(images.gbufferA, pixel);
    case PolyteSceneValue::Material:
        return ByteColor(images.gbufferB, pixel);
    case PolyteSceneValue::BaseColor:
        return ByteColor(images.gbufferC, pixel);
    case PolyteSceneValue::Emissive:
        return HalfColor(images.sceneColor, pixel);
    case PolyteSceneValue::Velocity:
        return WritesVelocityAt(images, pixel) ? HalfColor(images.velocity, pixel)
                                               : Vec3d(MissingVelocity, 0.0, 0.0);
    default:
        return Vec3d(HalfOf(images.velocity, pixel, 3), 0.0, 0.0);
    }
}

double LargestValueDifference(const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d difference = left - right;
    return math::Max(math::Abs(difference.x),
                     math::Max(math::Abs(difference.y), math::Abs(difference.z)));
}

// 표면이 있는 픽셀이다(shading model이 0이 아니다).
bool IsCovered(const PolyteSceneImages& images, usize pixel) noexcept {
    return images.gbufferB[pixel * 4 + 3] != 0;
}

bool HasSize(const PolyteSceneImages& images, usize pixels) noexcept {
    return images.gbufferA.Size() == pixels * 4 && images.gbufferB.Size() == pixels * 4 &&
           images.gbufferC.Size() == pixels * 4 && images.sceneColor.Size() == pixels * 8 &&
           images.velocity.Size() == pixels * 8;
}

} // namespace

Mat4d PolyteSceneTransform(PolyteSceneCase scene, uint32 object, uint32 phase) noexcept {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.6, 0.8), object == 0 ? 0.7 : -1.1);
    const Vec3d scale = object == 0 ? Vec3d(1.0, 1.0, 1.0) : Vec3d(-1.0, 1.2, 0.8);
    const double moved =
        scene == PolyteSceneCase::Moving && object == 0 ? SceneMoveStep * phase : 0.0;
    const Vec3d place(320.0, object == 0 ? moved - 140.0 : 140.0, moved * 0.5);
    return Mat4d::Scale(scale) * MakeRotation(turn) * Mat4d::Translation(place);
}

render::ViewDesc MakePolyteSceneView(uint32 phase) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = PolyteSceneSize;
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.renderPath = render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.time = SceneFrameTime * static_cast<float>(phase + 1);
    view.realTime = view.time;
    view.deltaTime = SceneFrameTime;
    view.realDeltaTime = SceneFrameTime;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RendererSystemSettings PolyteSceneSettings(bool polyte) noexcept {
    render::RendererSystemSettings settings;
    settings.polyte.enabled = polyte;
    settings.polyte.maxPixelsPerEdge = 0.01f;
    return settings;
}

void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    const bool sized = HasSize(polyte, pixels) && HasSize(meshes, pixels);
    check(sized, "scene PY images have the view size");
    if (!sized) {
        return;
    }

    uint32 covered = 0;
    uint32 edges = 0;
    uint32 moving = 0;
    ValueSum sums[PolyteSceneValueCount];
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const bool drawn = IsCovered(meshes, pixel);
        if (drawn != IsCovered(polyte, pixel)) {
            ++edges;
            continue;
        }

        if (!drawn) {
            continue;
        }

        ++covered;
        moving += WritesVelocityAt(meshes, pixel) ? 1u : 0u;
        for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
            const PolyteSceneValue value = static_cast<PolyteSceneValue>(index);
            const double difference = LargestValueDifference(ValueOf(polyte, value, pixel),
                                                             ValueOf(meshes, value, pixel));
            ValueSum& sum = sums[index];
            const bool outlier = difference > ValueRules[index].outlier;
            sum.total += outlier ? 0.0 : difference;
            sum.largest = math::Max(sum.largest, difference);
            sum.outliers += outlier ? 1u : 0u;
        }
    }

    printf("    scene PY %s: %u pixels compared, %u edge pixels, %u with velocity\n", run.name,
           covered, edges, moving);
    check(covered > pixels / 8 && edges <= covered * MaxEdgeRatio,
          "scene PY Polyte covers the pixels of the ordinary mesh");
    check(moving == (run.scene == PolyteSceneCase::Moving ? covered : 0u),
          "scene PY only the moving surfaces have a velocity");
    const double count = static_cast<double>(math::Max(covered, 1u));
    for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
        const ValueSum& sum = sums[index];
        printf("    scene PY %s value %u: mean %.5f, largest %.4f, outliers %u\n", run.name, index,
               sum.total / count, sum.largest, sum.outliers);
        check(sum.total / count <= ValueRules[index].mean &&
                  sum.outliers <= count * ValueRules[index].outlierRatio,
              ValueRules[index].what);
    }
}

} // namespace sandbox
