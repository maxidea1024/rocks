#include "MaterialSceneRadiaLeak.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"
#include "MaterialSceneRadiaGather.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::PixelColor;

// 처음부터 빛이 쌓이는 데 걸리는 수보다 넉넉하다(장면 RG의 GatherRelightFrames와 같은 까닭).
constexpr uint32 LeakWarmupFrames = 130;
constexpr double LeakCubeHalf = 50.0;
// 방 안쪽의 반 크기와 벽의 반 두께(cm)다.
const Vec3d LeakRoomHalf(200.0, 200.0, 150.0);
constexpr double LeakWallHalf = 1.0;
const Vec3d LeakCamera(-150.0, -140.0, 40.0);
constexpr double LeakPitch = -8.0;
constexpr double LeakYaw = 42.0;
// 샌 빛의 한도다. 해가 비추는 바깥 벽의 밝기에 견준다. 추적이 막는 몫과, 벽 바깥의 world probe가
// 섞이는 몫을 더한 것이다.
constexpr double LeakTraceLimit = 0.02;
constexpr double LeakAverageLimit = 0.03;
constexpr uint32 LeakPhases = 3;
// 픽셀 하나가 이보다 밝으면 샌 자국으로 센다.
constexpr double LeakSpotLimit = 0.05;
constexpr uint32 LeakSpotShare = 50;
// 두 그림의 잡음만큼은 더 새는 것으로 보지 않는다.
constexpr double LeakCompareMargin = 0.002;
// 샌 빛이 없는 방도 벽의 자체발광은 보여야 한다.
constexpr double LeakDarkShare = 0.5;

// 닫힌 방에서 모든 방향으로 같은, 자체발광이 끝없이 튕긴 밝기다.
Vec3d EnclosedRadiance() noexcept {
    const Vec3d color = radia_test::LitConstantColor();
    return Vec3d(radia_test::RadiaSceneEmissive / (1.0 - color.x),
                 radia_test::RadiaSceneEmissive / (1.0 - color.y),
                 radia_test::RadiaSceneEmissive / (1.0 - color.z));
}

// 해를 정면으로 받는 벽의 밝기 가운데 가장 밝은 성분이다.
double SunlitRadiance() noexcept {
    const Vec3d color = radia_test::LitConstantColor();
    const Vec3d sun = radia_test::RadiaSceneSunColor();
    return Vec3d(color.x * sun.x, color.y * sun.y, color.z * sun.z).MaxComponent() /
           math::Pi<double>;
}

} // namespace

uint32 RadiaLeakSceneFrames() noexcept {
    return LeakPhases * (LeakWarmupFrames + 1);
}

RadiaLeakSceneStep RadiaLeakSceneStepOf(uint32 frame) noexcept {
    constexpr uint32 PhaseFrames = LeakWarmupFrames + 1;
    RadiaLeakSceneStep step;
    step.rayTracing = frame >= PhaseFrames;
    step.worldProbes = frame < (LeakPhases - 1) * PhaseFrames;
    step.compares = frame % PhaseFrames == LeakWarmupFrames;
    return step;
}

Mat4d RadiaLeakSceneTransform(uint32 wall) noexcept {
    const uint32 axis = wall / 2;
    const double side = wall % 2 == 0 ? -1.0 : 1.0;
    // 벽은 이웃 벽의 두께만큼 길어 모서리에서 겹친다.
    const auto halfOf = [&](uint32 index) noexcept {
        return index == axis ? LeakWallHalf : LeakRoomHalf[index] + 2.0 * LeakWallHalf;
    };
    const auto centerOf = [&](uint32 index) noexcept {
        return index == axis ? side * (LeakRoomHalf[index] + LeakWallHalf) : 0.0;
    };
    const Vec3d half(halfOf(0), halfOf(1), halfOf(2));
    const Vec3d center(centerOf(0), centerOf(1), centerOf(2));
    return Mat4d::Scale(half * (1.0 / LeakCubeHalf)) * Mat4d::Translation(center);
}

render::ViewDesc MakeRadiaLeakSceneView() noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RadiaLeakSceneSize);
    view.cameraLocation = LeakCamera;
    view.cameraRotation = Rotator<double>(LeakPitch, LeakYaw, 0.0);
    view.renderPath = render::RenderPath::Deferred;
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
    return view;
}

render::RendererSystemSettings RadiaLeakSceneSettings(const RadiaLeakSceneStep& step) noexcept {
    RadiaGatherSceneStep gather;
    gather.rayTracing = step.rayTracing;
    gather.worldProbes = step.worldProbes;
    return RadiaGatherSceneSettings(gather);
}

uint32 RadiaLeakSceneRows() noexcept {
    return static_cast<uint32>(RadiaLeakSceneSize.y) *
           radia_test::RadiaGatherImageOcclusionRow(render::RenderPath::Deferred);
}

void CheckRadiaLeakScene(const RadiaLeakSceneStep& step, const Array<uint8>& gather,
                         RadiaLeakSceneState& state, RadiaLeakSceneCheckFn check) noexcept {
    const usize width = static_cast<usize>(RadiaLeakSceneSize.x);
    const usize count = width * static_cast<usize>(RadiaLeakSceneSize.y);
    const bool sized = gather.Size() == width * RadiaLeakSceneRows() * 8;
    check(sized, "scene RK the indirect light has its size");
    if (!sized) {
        return;
    }

    const Vec3d expected = EnclosedRadiance();
    const double sunlit = SunlitRadiance();
    Vec3d sum = Vec3d::Zero();
    uint32 spots = 0;
    for (usize index = 0; index < count; ++index) {
        const Vec3d value = PixelColor(gather, index);
        sum = sum + value;
        spots += (value - expected).MaxComponent() > LeakSpotLimit * sunlit ? 1u : 0u;
    }

    const Vec3d average = sum * (1.0 / static_cast<double>(count));
    const double leak = math::Max((average - expected).MaxComponent(), 0.0) / sunlit;
    printf("    scene RK traced through %s%s: (%.4f, %.4f, %.4f), closed room (%.4f, %.4f, %.4f); "
           "leak %.4f of the sunlit wall, %u bright pixels\n",
           step.rayTracing ? "triangles" : "distance fields",
           step.worldProbes ? "" : " without world probes", average.x, average.y, average.z,
           expected.x, expected.y, expected.z, leak, spots);
    check(average.x >= expected.x * LeakDarkShare,
          "scene RK the closed room keeps the light its walls emit");
    if (!step.rayTracing) {
        state.fieldLeak = leak;
        return;
    }

    if (!step.worldProbes) {
        check(leak <= LeakTraceLimit, "scene RK thin walls keep the light outside of the rays");
        check(leak <= state.rayLeak + LeakCompareMargin,
              "scene RK the room is no brighter without its world probes");
        return;
    }

    state.rayLeak = leak;
    check(leak <= LeakAverageLimit, "scene RK thin walls keep the light outside");
    check(spots * LeakSpotShare <= count, "scene RK the traced room has no bright spots");
    check(leak <= state.fieldLeak + LeakCompareMargin,
          "scene RK rays leak no more than distance fields");
}

} // namespace sandbox
