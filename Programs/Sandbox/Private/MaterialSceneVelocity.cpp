#include "MaterialSceneVelocity.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// cube 앞면까지의 거리와 cube 사이 간격(cm)이다.
constexpr double FaceDistance = 450.0;
constexpr double CubeHalf = 50.0;
constexpr double CubeSpacing = 150.0;
// 움직이는 cube의 한 프레임 이동(cm)이다.
constexpr double MoveStep = 5.0;
// 물결 재질의 변위 = 시간(초) × 이 값(cm)이다(M_WaveOffset).
constexpr double WaveSpeed = 100.0;
constexpr float FirstTime = 0.2f;
constexpr float FrameTime = 0.1f;
// M_Pdo의 깊이 밀기(cm)다.
constexpr double PushOffset = 10.0;
// 끄기 거리 시험의 거리(cm — 모든 cube가 이보다 멀다)다.
constexpr double FarDisableDistance = 200.0;
constexpr double VelocityTolerance = 1.0e-4;
// 깊이 비 허용이다(이동이 화면 평면 안이라 기대 값은 0이다).
constexpr double DepthRatioTolerance = 1.0e-4;
constexpr usize PixelChannels = 2;

// 화소의 앞면 위치(y, z)다. 수평 화각 90°라 화면 가장자리가 거리와 같다.
Vec2d FacePosition(int32 x, int32 y) noexcept {
    const double aspect =
        static_cast<double>(VelocitySceneSize.x) / static_cast<double>(VelocitySceneSize.y);
    const double ndcX = (x + 0.5) / static_cast<double>(VelocitySceneSize.x) * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / static_cast<double>(VelocitySceneSize.y) * 2.0;
    return Vec2d(ndcX * FaceDistance, ndcY * FaceDistance / aspect);
}

IntVec2 PixelAt(double y, double z) noexcept {
    const double aspect =
        static_cast<double>(VelocitySceneSize.x) / static_cast<double>(VelocitySceneSize.y);
    const double u = y / FaceDistance * 0.5 + 0.5;
    const double v = 0.5 - z * aspect / FaceDistance * 0.5;
    return IntVec2(static_cast<int32>(u * VelocitySceneSize.x),
                   static_cast<int32>(v * VelocitySceneSize.y));
}

struct Sample {
    double x = 0.0;
    double y = 0.0;
    bool written = false;
};

Sample VelocityAt(const Array<uint8>& image, const IntVec2& pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    const usize at = (static_cast<usize>(pixel.y) * static_cast<usize>(VelocitySceneSize.x) +
                      static_cast<usize>(pixel.x)) *
                     PixelChannels;
    Sample sample;
    sample.x = static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at]));
    sample.y = static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 1]));
    sample.written = sample.x < static_cast<double>(render::RendererVelocityNotWrittenMarker);
    return sample;
}

double CenterY(VelocitySceneObject object) noexcept {
    return (static_cast<double>(object) - (VelocitySceneObjectCount - 1) / 2.0) * CubeSpacing;
}

bool Moves(VelocitySceneObject object) noexcept {
    return object == VelocitySceneObject::MovingMasked ||
           object == VelocitySceneObject::MovingPushed;
}

double Error(const Sample& sample, double x, double y) noexcept {
    return sample.written ? math::Max(math::Abs(sample.x - x), math::Abs(sample.y - y)) : 1.0;
}

Mat4d VelocityObjectTransform(uint32 index, uint32 step) noexcept {
    const VelocitySceneObject object = static_cast<VelocitySceneObject>(index);
    const double moved = Moves(object) ? MoveStep * static_cast<double>(step) : 0.0;
    return Mat4d::Translation(Vec3d(FaceDistance + CubeHalf, CenterY(object) + moved, 0.0));
}

void SetVelocityObjectOffset(uint32 index, render::RenderInstanceDesc& desc) noexcept {
    const VelocitySceneObject object = static_cast<VelocitySceneObject>(index);
    desc.evaluateWorldPositionOffset = object != VelocitySceneObject::WavingOff;
    desc.worldPositionOffsetDisableDistance =
        object == VelocitySceneObject::WavingFar ? FarDisableDistance : 0.0;
}

// velocity는 화면 이동, depth는 깊이 비와 화소 표시다(VelocitySceneReadback).
void CheckVelocityScene(const Array<uint8>& velocity, const Array<uint8>& depth, bool limited,
                        VelocitySceneCheck check) noexcept;

} // namespace

render::ViewDesc MakeVelocitySceneView(render::RenderPath path, uint32 step) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = VelocitySceneSize;
    view.bufferSize = VelocitySceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.time = FirstTime + FrameTime * static_cast<float>(step);
    view.realTime = view.time;
    view.deltaTime = FrameTime;
    view.realDeltaTime = FrameTime;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

VelocitySceneCase MaterialVelocitySceneCase(bool limited) noexcept {
    VelocitySceneCase result;
    result.name = "scene WV";
    result.id = render::RenderSceneId{59, 1, 0};
    result.objectCount = VelocitySceneObjectCount;
    result.transform = &VelocityObjectTransform;
    result.setup = &SetVelocityObjectOffset;
    result.offsetLimit = limited ? VelocitySceneOffsetLimit : 0.0f;
    if (limited) {
        result.check = [](const VelocitySceneReadback& read, VelocitySceneCheck check) noexcept {
            CheckVelocityScene(read.velocity, read.velocityDepth, true, check);
        };
    } else {
        result.check = [](const VelocitySceneReadback& read, VelocitySceneCheck check) noexcept {
            CheckVelocityScene(read.velocity, read.velocityDepth, false, check);
        };
    }

    return result;
}

namespace {

void CheckVelocityScene(const Array<uint8>& velocity, const Array<uint8>& depth, bool limited,
                        VelocitySceneCheck check) noexcept {
    const usize bytes = static_cast<usize>(VelocitySceneSize.x) *
                        static_cast<usize>(VelocitySceneSize.y) * PixelChannels * sizeof(uint16);
    check(velocity.Size() == bytes, "scene WV velocity has the view size");
    if (velocity.Size() != bytes) {
        return;
    }

    const char* const run = limited ? "limited" : "unlimited";
    const double aspect =
        static_cast<double>(VelocitySceneSize.x) / static_cast<double>(VelocitySceneSize.y);
    // 이전 위치가 왼쪽이라 x는 음수다. 거리가 같은 앞면은 화소마다 같은 값이다.
    const double moveX = -MoveStep / FaceDistance * 0.5;

    // 마스크: 앞면 안 화소는 버렸거나(표지) 이동 값이다.
    uint32 kept = 0;
    uint32 clipped = 0;
    double maskedError = 0.0;
    const double maskedY = CenterY(VelocitySceneObject::MovingMasked) + MoveStep;
    const IntVec2 low = PixelAt(maskedY - CubeHalf + 4.0, CubeHalf - 4.0);
    const IntVec2 high = PixelAt(maskedY + CubeHalf - 4.0, -CubeHalf + 4.0);
    for (int32 y = low.y; y <= high.y; ++y) {
        for (int32 x = low.x; x <= high.x; ++x) {
            const Sample sample = VelocityAt(velocity, IntVec2(x, y));
            if (sample.written) {
                ++kept;
                maskedError = math::Max(maskedError, Error(sample, moveX, 0.0));
            } else {
                ++clipped;
            }
        }
    }

    printf("    scene WV %s: masked kept %u, clipped %u, error %.6f\n", run, kept, clipped,
           maskedError);
    check(kept > 0 && clipped > 0 && maskedError <= VelocityTolerance,
          "scene WV moving masked pixels write the move and clipped pixels write nothing");

    // 물결: 위로 올라간 만큼이다(제한이 있으면 현재 변위만 잘린다). 화면 y는 아래쪽이라 양수다.
    const double previousLift = WaveSpeed * static_cast<double>(FirstTime);
    const double currentLift = WaveSpeed * static_cast<double>(FirstTime + FrameTime);
    const double lift =
        (limited ? math::Min(currentLift, static_cast<double>(VelocitySceneOffsetLimit))
                 : currentLift);
    const double waveY = (lift - previousLift) * aspect / FaceDistance * 0.5;
    const double wavingY = CenterY(VelocitySceneObject::Waving);
    const double center = Error(VelocityAt(velocity, PixelAt(wavingY, lift)), 0.0, waveY);
    // 올라간 윗부분(제자리 cube의 위)에도 있고, 그 위에는 없다.
    const Sample raised = VelocityAt(velocity, PixelAt(wavingY, CubeHalf + lift - 5.0));
    const Sample above = VelocityAt(velocity, PixelAt(wavingY, CubeHalf + lift + 5.0));
    printf("    scene WV %s: wave error %.6f, raised edge %.6f\n", run, center,
           Error(raised, 0.0, waveY));
    check(center <= VelocityTolerance && Error(raised, 0.0, waveY) <= VelocityTolerance &&
              !above.written,
          "scene WV a still mesh writes the velocity of its limited vertex offset");

    const double offY = CenterY(VelocitySceneObject::WavingOff);
    check(!VelocityAt(velocity, PixelAt(offY, 0.0)).written &&
              !VelocityAt(velocity, PixelAt(offY, CubeHalf + lift - 5.0)).written,
          "scene WV a still mesh with its vertex offset turned off writes no velocity");

    const double farY = CenterY(VelocitySceneObject::WavingFar);
    const double farError = Error(VelocityAt(velocity, PixelAt(farY, 0.0)), 0.0, 0.0);
    check(farError <= VelocityTolerance &&
              !VelocityAt(velocity, PixelAt(farY, CubeHalf + 5.0)).written,
          "scene WV a mesh past its disable distance stays in place and writes zero velocity");

    // PDO: 두 clip의 w에 같은 깊이 이동을 더한다. 이동은 시선과 카메라 방향 사이 각만큼 준다.
    double pushedError = 0.0;
    const double pushedY = CenterY(VelocitySceneObject::MovingPushed) + MoveStep;
    for (const double z : {-30.0, 0.0, 30.0}) {
        const IntVec2 pixel = PixelAt(pushedY, z);
        const Vec2d face = FacePosition(pixel.x, pixel.y);
        const double length = Vec3d(FaceDistance, face.x, face.y).Length();
        const double depth = FaceDistance + PushOffset * FaceDistance / length;
        pushedError = math::Max(pushedError,
                                Error(VelocityAt(velocity, pixel), -MoveStep / depth * 0.5, 0.0));
    }

    printf("    scene WV %s: depth offset error %.6f\n", run, pushedError);
    check(pushedError <= VelocityTolerance,
          "scene WV pixel depth offset moves both positions of the velocity");

    // 화소 애니메이션: 서 있어도 velocity 0을 쓴다. 깊이 비는 모든 cube가 0이고(카메라와의 거리가
    // 바뀌지 않는다) 표시는 이 cube에만 있다. 쓰지 않은 화소는 둘 다 0이다.
    const IntVec2 animated = PixelAt(CenterY(VelocitySceneObject::Animated), 0.0);
    const double animatedError = Error(VelocityAt(velocity, animated), 0.0, 0.0);
    check(animatedError <= VelocityTolerance,
          "scene WV a still mesh with pixel animation writes zero velocity");
    if (depth.IsEmpty()) {
        return;
    }

    check(depth.Size() == bytes, "scene WV velocity depth has the view size");
    if (depth.Size() != bytes) {
        return;
    }

    // 이 cube는 화면 오른쪽 끝이라 앞면보다 왼쪽에 옆면이 보인다. 바로 왼쪽 cube 앞면의 오른쪽
    // 모서리부터가 이 cube다.
    const double neighborRight = CenterY(VelocitySceneObject::MovingPushed) + MoveStep + CubeHalf;
    double depthError = 0.0;
    uint32 flagged = 0;
    uint32 misplaced = 0;
    for (int32 y = 0; y < VelocitySceneSize.y; ++y) {
        for (int32 x = 0; x < VelocitySceneSize.x; ++x) {
            const Sample motion = VelocityAt(velocity, IntVec2(x, y));
            const Sample extra = VelocityAt(depth, IntVec2(x, y));
            const bool expected = motion.written && FacePosition(x, y).x > neighborRight;
            depthError = math::Max(depthError, math::Abs(extra.x));
            flagged += expected ? 1u : 0u;
            misplaced += extra.y != (expected ? 1.0 : 0.0) ? 1u : 0u;
        }
    }

    printf("    scene WV %s: depth ratio error %.6f, animated pixels %u, misplaced flags %u\n", run,
           depthError, flagged, misplaced);
    check(depthError <= DepthRatioTolerance && flagged > 0 && misplaced == 0,
          "scene WV only the animated mesh writes the pixel animation flag");
}

} // namespace

} // namespace sandbox
