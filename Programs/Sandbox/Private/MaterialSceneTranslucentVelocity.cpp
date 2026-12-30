#include "MaterialSceneTranslucentVelocity.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// cube 앞면까지의 거리와 cube 사이 간격(cm)이다.
constexpr double TranslucentFaceDistance = 450.0;
constexpr double TranslucentCubeHalf = 50.0;
constexpr double TranslucentCubeSpacing = 200.0;
constexpr double TranslucentMoveStep = 5.0;
constexpr double TranslucentNearPlane = 10.0;
// 앞면 가장자리에서 뺀 폭(cm)이다.
constexpr double FaceMargin = 5.0;
// 불투명도가 이 값보다 작으면 버린다(머티리얼 clip + 1/255).
constexpr double TranslucentClip = 0.3333 + 1.0 / 255.0;
constexpr double StrongResponsiveness = 0.5;
constexpr double TranslucentVelocityTolerance = 1.0e-4;
constexpr double TranslucentDepthTolerance = 1.0e-5;
// 텍스처 좌표로 나뉜 넓이 비의 허용이다(앞면 폭이 화소 약 25개다).
constexpr double FractionTolerance = 0.06;

constexpr uint32 TranslucentVelocityObjectCount =
    static_cast<uint32>(TranslucentVelocityObject::Count);

bool TranslucentObjectMoves(TranslucentVelocityObject object) noexcept {
    return object != TranslucentVelocityObject::Responsive;
}

double TranslucentObjectY(TranslucentVelocityObject object, uint32 step) noexcept {
    const double center =
        (static_cast<double>(object) - (TranslucentVelocityObjectCount - 1) / 2.0) *
        TranslucentCubeSpacing;
    return center +
           (TranslucentObjectMoves(object) ? TranslucentMoveStep * static_cast<double>(step) : 0.0);
}

Mat4d TranslucentObjectTransform(uint32 index, uint32 step) noexcept {
    return Mat4d::Translation(
        Vec3d(TranslucentFaceDistance + TranslucentCubeHalf,
              TranslucentObjectY(static_cast<TranslucentVelocityObject>(index), step), 0.0));
}

// 앞면 한 곳(가장자리를 뺀)의 화소를 모은 결과다.
struct FaceStatistics {
    uint32 pixels = 0;
    uint32 written = 0;
    // 화소 표시가 1과 3인 화소 수, 그 밖의 값인 화소 수다.
    uint32 flagged = 0;
    uint32 strong = 0;
    uint32 otherFlags = 0;
    // 쓴 화소의 이동 오차와 깊이 비의 최댓값이다.
    double motionError = 0.0;
    double depthRatio = 0.0;
    // 깊이가 앞면과 같은 화소 수와 배경(0)인 화소 수, velocity를 썼는데 깊이가 앞면이 아닌 화소
    // 수다.
    uint32 faceDepth = 0;
    uint32 emptyDepth = 0;
    uint32 mismatched = 0;
};

double HalfAt(const Array<uint8>& bytes, usize index) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half, bytes.Data() + index * sizeof(half), sizeof(half));
    return static_cast<double>(platform::PlatformMath::HalfToFloat(half));
}

// step번째 프레임의 앞면이다. withVelocity가 거짓이면 깊이만 센다.
FaceStatistics MeasureFace(const VelocitySceneReadback& read, TranslucentVelocityObject object,
                           uint32 step, bool withVelocity) noexcept {
    FaceStatistics result;
    const double aspect =
        static_cast<double>(VelocitySceneSize.x) / static_cast<double>(VelocitySceneSize.y);
    const double centerY = TranslucentObjectY(object, step);
    const double half = TranslucentCubeHalf - FaceMargin;
    const double moveX =
        TranslucentObjectMoves(object) ? -TranslucentMoveStep / TranslucentFaceDistance * 0.5 : 0.0;
    const double faceDepth = TranslucentNearPlane / TranslucentFaceDistance;
    const Array<uint8>& depth = read.depth[step];
    for (int32 y = 0; y < VelocitySceneSize.y; ++y) {
        const double ndcY = 1.0 - (y + 0.5) / static_cast<double>(VelocitySceneSize.y) * 2.0;
        const double worldZ = ndcY * TranslucentFaceDistance / aspect;
        for (int32 x = 0; x < VelocitySceneSize.x; ++x) {
            const double ndcX = (x + 0.5) / static_cast<double>(VelocitySceneSize.x) * 2.0 - 1.0;
            const double worldY = ndcX * TranslucentFaceDistance;
            if (math::Abs(worldY - centerY) > half || math::Abs(worldZ) > half) {
                continue;
            }

            const usize at = static_cast<usize>(y) * static_cast<usize>(VelocitySceneSize.x) +
                             static_cast<usize>(x);
            ++result.pixels;
            bool wrote = false;
            if (withVelocity) {
                const double motionX = HalfAt(read.velocity, at * 2);
                const double motionY = HalfAt(read.velocity, at * 2 + 1);
                wrote = motionX < static_cast<double>(render::RendererVelocityNotWrittenMarker);
                if (wrote) {
                    ++result.written;
                    result.motionError =
                        math::Max(result.motionError,
                                  math::Max(math::Abs(motionX - moveX), math::Abs(motionY)));
                }

                if (!read.velocityDepth.IsEmpty()) {
                    const double flags = HalfAt(read.velocityDepth, at * 2 + 1);
                    result.depthRatio =
                        math::Max(result.depthRatio, math::Abs(HalfAt(read.velocityDepth, at * 2)));
                    result.flagged += flags == 1.0 ? 1u : 0u;
                    result.strong += flags == 3.0 ? 1u : 0u;
                    result.otherFlags += flags != 0.0 && flags != 1.0 && flags != 3.0 ? 1u : 0u;
                }
            }

            if (!depth.IsEmpty()) {
                float device = 0.0f;
                platform::MemoryCopy(&device, depth.Data() + at * sizeof(device), sizeof(device));
                const bool onFace =
                    math::Abs(static_cast<double>(device) - faceDepth) <= TranslucentDepthTolerance;
                result.faceDepth += onFace ? 1u : 0u;
                result.emptyDepth += device == 0.0f ? 1u : 0u;
                result.mismatched += wrote && !onFace ? 1u : 0u;
            }
        }
    }

    return result;
}

double Fraction(uint32 count, uint32 total) noexcept {
    return total > 0 ? static_cast<double>(count) / static_cast<double>(total) : 0.0;
}

// 텍스처 좌표가 cut 이상인 화소의 비다(앞면에서 가장자리를 뺀 범위 안, 방향과 무관하게 거의 같다).
double FractionAbove(double cut) noexcept {
    const double margin = FaceMargin / (TranslucentCubeHalf * 2.0);
    return (1.0 - margin - cut) / (1.0 - 2.0 * margin);
}

void CheckTranslucentVelocityScene(const VelocitySceneReadback& read,
                                   VelocitySceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(VelocitySceneSize.x) * static_cast<usize>(VelocitySceneSize.y);
    const bool sized =
        read.velocity.Size() == pixels * 2 * sizeof(uint16) &&
        (read.velocityDepth.IsEmpty() || read.velocityDepth.Size() == read.velocity.Size());
    check(sized, "scene TV velocity has the view size");
    if (!sized) {
        return;
    }

    const bool hasDepth = !read.depth[1].IsEmpty();
    const double kept = FractionAbove(TranslucentClip);

    // 움직이는 반투명: 불투명도가 충분한 화소만 이동 값과 앞면의 깊이를 쓴다.
    const FaceStatistics moving = MeasureFace(read, TranslucentVelocityObject::Moving, 1, true);
    printf("    scene TV moving: %u of %u pixels written (expected %.3f), motion error %.6f, "
           "face depth %u, empty depth %u\n",
           moving.written, moving.pixels, kept, moving.motionError, moving.faceDepth,
           moving.emptyDepth);
    check(math::Abs(Fraction(moving.written, moving.pixels) - kept) <= FractionTolerance &&
              moving.motionError <= TranslucentVelocityTolerance,
          "scene TV a moving translucent mesh writes its velocity above the clip value");
    check(!hasDepth || (moving.faceDepth == moving.written && moving.mismatched == 0 &&
                        moving.emptyDepth == moving.pixels - moving.written),
          "scene TV a translucent mesh writes depth exactly where it writes velocity");
    check(moving.flagged + moving.strong + moving.otherFlags == 0,
          "scene TV a translucent mesh without responsiveness writes no pixel flags");

    // 이력이 없는 첫 프레임에도 깊이는 쓴다.
    if (hasDepth && !read.depth[0].IsEmpty()) {
        const FaceStatistics first = MeasureFace(read, TranslucentVelocityObject::Moving, 0, false);
        check(math::Abs(Fraction(first.faceDepth, first.pixels) - kept) <= FractionTolerance,
              "scene TV the first frame writes the translucent depth without a velocity history");
    }

    const FaceStatistics fromDepth =
        MeasureFace(read, TranslucentVelocityObject::FromDepth, 1, true);
    check(fromDepth.written == 0 && (!hasDepth || fromDepth.faceDepth == fromDepth.pixels),
          "scene TV velocity from depth writes the depth and leaves the velocity unwritten");

    const FaceStatistics off = MeasureFace(read, TranslucentVelocityObject::Off, 1, true);
    check(off.written == 0 && (!hasDepth || off.emptyDepth == off.pixels),
          "scene TV a translucent mesh without the setting writes neither depth nor velocity");

    // 서 있는 불투명: 이동 0을 쓰고, 표시는 텍스처 좌표의 반을 경계로 1과 3이다.
    const FaceStatistics responsive =
        MeasureFace(read, TranslucentVelocityObject::Responsive, 1, true);
    printf("    scene TV responsive: %u of %u pixels written, flags %u and %u, other %u\n",
           responsive.written, responsive.pixels, responsive.flagged, responsive.strong,
           responsive.otherFlags);
    check(responsive.written == responsive.pixels &&
              responsive.motionError <= TranslucentVelocityTolerance &&
              responsive.depthRatio <= TranslucentVelocityTolerance,
          "scene TV a still mesh with temporal responsiveness writes zero velocity");
    check(read.velocityDepth.IsEmpty() ||
              (responsive.flagged + responsive.strong == responsive.pixels &&
               math::Abs(Fraction(responsive.strong, responsive.pixels) -
                         FractionAbove(StrongResponsiveness)) <= FractionTolerance),
          "scene TV temporal responsiveness writes its pixel flags");
}

} // namespace

VelocitySceneCase TranslucentVelocitySceneCase() noexcept {
    VelocitySceneCase result;
    result.name = "scene TV";
    result.id = render::RenderSceneId{71, 1, 0};
    result.objectCount = TranslucentVelocityObjectCount;
    result.transform = &TranslucentObjectTransform;
    result.check = &CheckTranslucentVelocityScene;
    return result;
}

} // namespace sandbox
