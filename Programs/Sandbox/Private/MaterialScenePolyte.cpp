#include "MaterialScenePolyte.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// 두 삼각형의 경계가 1/256 픽셀까지 달라 가장자리 픽셀은 한쪽에만 있을 수 있다.
constexpr double MaxEdgeRatio = 0.02;
// 값이 크게 다른 픽셀이다. 섹션의 경계와 가장자리에서만 난다.
constexpr double OutlierRatio = 0.02;

// 값 하나(또는 셋)의 견주는 방법이다.
struct ValueRule {
    const char* what = "";
    // 이보다 큰 차이는 OutlierRatio만큼의 픽셀에서만 난다.
    double outlier = 0.0;
    double mean = 0.0;
};

enum class PolyteSceneValue : uint8 {
    Normal,
    Material,
    BaseColor,
    Emissive,
    Count
};

constexpr uint32 PolyteSceneValueCount = static_cast<uint32>(PolyteSceneValue::Count);

// 법선은 두 쪽의 저장 정밀도(8 bit)가 다르다. 자체발광은 화면 미분이라 한쪽이 앞쪽 픽셀, 다른 쪽이
// 2 × 2 묶음의 차이다.
constexpr ValueRule ValueRules[PolyteSceneValueCount] = {
    {"scene PY Polyte writes the normals of the ordinary mesh", 0.03, 0.006},
    {"scene PY Polyte writes the material values of the ordinary mesh", 0.02, 0.004},
    {"scene PY Polyte writes the base color of the ordinary mesh", 0.03, 0.005},
    {"scene PY Polyte writes the emissive derivatives of the ordinary mesh", 0.05, 0.01}};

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

Vec3d HalfColor(const Array<uint8>& image, usize pixel) noexcept {
    uint16 half[3] = {};
    platform::MemoryCopy(half, image.Data() + pixel * 4 * sizeof(uint16), sizeof(half));
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(half[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(half[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(half[2])));
}

Vec3d ValueOf(const PolyteSceneImages& images, PolyteSceneValue value, usize pixel) noexcept {
    switch (value) {
    case PolyteSceneValue::Normal:
        return PackedNormal(images.gbufferA, pixel);
    case PolyteSceneValue::Material:
        return ByteColor(images.gbufferB, pixel);
    case PolyteSceneValue::BaseColor:
        return ByteColor(images.gbufferC, pixel);
    default:
        return HalfColor(images.sceneColor, pixel);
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
           images.gbufferC.Size() == pixels * 4 && images.sceneColor.Size() == pixels * 8;
}

} // namespace

Mat4d PolyteSceneTransform(uint32 object) noexcept {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.6, 0.8), object == 0 ? 0.7 : -1.1);
    const Vec3d scale = object == 0 ? Vec3d(1.0, 1.0, 1.0) : Vec3d(-1.0, 1.2, 0.8);
    const Vec3d place(320.0, object == 0 ? -140.0 : 140.0, 0.0);
    return Mat4d::Scale(scale) * MakeRotation(turn) * Mat4d::Translation(place);
}

render::ViewDesc MakePolyteSceneView() noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = PolyteSceneSize;
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.renderPath = render::RenderPath::Deferred;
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
                      const char* storage, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    const bool sized = HasSize(polyte, pixels) && HasSize(meshes, pixels);
    check(sized, "scene PY images have the view size");
    if (!sized) {
        return;
    }

    uint32 covered = 0;
    uint32 edges = 0;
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
        for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
            const PolyteSceneValue value = static_cast<PolyteSceneValue>(index);
            const double difference = LargestValueDifference(ValueOf(polyte, value, pixel),
                                                             ValueOf(meshes, value, pixel));
            ValueSum& sum = sums[index];
            sum.total += difference;
            sum.largest = math::Max(sum.largest, difference);
            sum.outliers += difference > ValueRules[index].outlier ? 1u : 0u;
        }
    }

    printf("    scene PY %s: %u pixels compared, %u edge pixels\n", storage, covered, edges);
    check(covered > pixels / 8 && edges <= covered * MaxEdgeRatio,
          "scene PY Polyte covers the pixels of the ordinary mesh");
    const double count = static_cast<double>(math::Max(covered, 1u));
    for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
        const ValueSum& sum = sums[index];
        printf("    scene PY %s value %u: mean %.5f, largest %.4f, outliers %u\n", storage, index,
               sum.total / count, sum.largest, sum.outliers);
        check(sum.total / count <= ValueRules[index].mean && sum.outliers <= count * OutlierRatio,
              ValueRules[index].what);
    }
}

} // namespace sandbox
