#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/ScreenSpaceReflectionsTemporal.h>
#include <TestSupport/Test.h>

// RS10c SSR 시간 필터 CPU 시험이다(Docs/Design/Renderer 34.2절 — UE IsSSRTemporalPassRequired·
// AddTemporalAAPass(ScreenSpaceReflections)): 실행 조건, 셰이더 상수(history UV 사상·자르기
// 한계·노출 보정·표지·프레임 번호), CPU 참조의 입력 거부·사각형 밖 0·cut(blend 1)·history
// clamp·불투명 알파 snap.
using namespace rocks;

namespace screen_space_reflections_temporal_tests_file {

namespace {

bool Near(float value, float expected, float tolerance = 1e-5f) noexcept {
    const float difference = value - expected;
    return (difference < 0.0f ? -difference : difference) <= tolerance;
}

// 6 × 4 extent, view 사각형 (1, 0)–(4 × 4)의 참조 입력이다(행렬 항등, velocity 없음).
struct TemporalTestInputs {
    explicit TemporalTestInputs(Allocator& allocator) noexcept
        : reflections(allocator), deviceZ(allocator), history(allocator), out(allocator) {
        (void)reflections.TryResize(24);
        (void)deviceZ.TryResize(24);
        (void)history.TryResize(24);
        (void)out.TryResize(24);
        for (usize index = 0; index < 24; ++index) {
            reflections[index] = Vec4(0.25f, 0.5f, 0.75f, 0.5f);
            deviceZ[index] = 0.5f;
            history[index] = Vec4(0.25f, 0.5f, 0.75f, 0.5f);
        }
    }

    render::ScreenSpaceReflectionTemporalReferenceInputs Inputs() const noexcept {
        render::ScreenSpaceReflectionTemporalReferenceInputs inputs;
        inputs.extent = IntVec2(6, 4);
        inputs.reflections = reflections.View();
        inputs.deviceZ = deviceZ.View();
        inputs.historyExtent = IntVec2(6, 4);
        inputs.history = history.View();
        return inputs;
    }

    Array<Vec4> reflections;
    Array<float> deviceZ;
    Array<Vec4> history;
    Array<Vec4> out;
};

render::ScreenSpaceReflectionTemporalSetupInputs SetupInputs(bool history) noexcept {
    render::ScreenSpaceReflectionTemporalSetupInputs inputs;
    inputs.rectMin = IntVec2(1, 0);
    inputs.rectSize = IntVec2(4, 4);
    inputs.historyPresent = history;
    inputs.historyExtent = IntVec2(6, 4);
    inputs.historyRectMin = IntVec2(1, 0);
    inputs.historyRectSize = IntVec2(4, 4);
    return inputs;
}

bool InsideRect(usize index) noexcept {
    const usize x = index % 6;
    return x >= 1 && x <= 4;
}

} // namespace

// UE IsSSRTemporalPassRequired: 시간 AA가 아니거나 r.SSR.Temporal이면 돈다.
TEST(ScreenSpaceReflectionsTemporal_RequiredFollowsAntiAliasingAndSetting) {
    CHECK(render::ScreenSpaceReflectionTemporalRequired(false, false));
    CHECK(!render::ScreenSpaceReflectionTemporalRequired(true, false));
    CHECK(render::ScreenSpaceReflectionTemporalRequired(true, true));
    CHECK(render::ScreenSpaceReflectionTemporalRequired(false, true));
}

// history UV 사상은 이전 사각형·extent(UE ScreenPosToHistoryBufferUV), 자르기 한계는 1 − 1/이전
// 크기, 노출 보정은 현재 ÷ 이전 preExposure, 프레임 번호는 mod 8이다.
TEST(ScreenSpaceReflectionsTemporal_SetupMapsThePreviousRect) {
    render::ScreenSpaceReflectionTemporalSetupInputs inputs;
    inputs.rectMin = IntVec2(2, 3);
    inputs.rectSize = IntVec2(64, 32);
    inputs.jitter = Vec2(0.25f, -0.125f);
    inputs.frameIndex = 13;
    inputs.preExposure = 2.0f;
    inputs.historyPresent = true;
    inputs.historyExtent = IntVec2(100, 60);
    inputs.historyRectMin = IntVec2(4, 2);
    inputs.historyRectSize = IntVec2(80, 50);
    inputs.historyPreExposure = 4.0f;
    inputs.velocityMissing = false;
    inputs.exposurePresent = true;
    const render::ScreenSpaceReflectionTemporalSetup setup =
        render::ComputeScreenSpaceReflectionTemporalSetup(inputs);
    CHECK(Near(setup.historyUv.x, 40.0f / 100.0f));
    CHECK(Near(setup.historyUv.y, -25.0f / 60.0f));
    CHECK(Near(setup.historyUv.z, 44.0f / 100.0f));
    CHECK(Near(setup.historyUv.w, 27.0f / 60.0f));
    CHECK(Near(setup.screenPosAbsMax.x, 1.0f - 1.0f / 80.0f));
    CHECK(Near(setup.screenPosAbsMax.y, 1.0f - 1.0f / 50.0f));
    CHECK(Near(setup.historyPreExposureCorrection, 0.5f));
    CHECK(Near(setup.oneOverPreExposure, 0.5f));
    CHECK(setup.frameIndexMod8 == 5);
    CHECK(setup.flags == render::ScreenSpaceReflectionTemporalFlagExposure);
    CHECK(setup.rectMin == IntVec2(2, 3));
    CHECK(setup.rectSize == IntVec2(64, 32));

    const render::ScreenSpaceReflectionTemporalConstants constants = render::ToShader(setup);
    CHECK(Near(constants.control.x, 0.25f));
    CHECK(Near(constants.control.y, -0.125f));
    CHECK(Near(constants.control.z, 5.0f));
    CHECK(Near(constants.control.w,
               static_cast<float>(render::ScreenSpaceReflectionTemporalFlagExposure)));
    CHECK(constants.rect.x == 2 && constants.rect.w == 32);
}

// history가 없거나(첫 프레임·reset·직전 프레임에 pass 없음) 크기가 틀리면 cut(UE BlackDummy
// 사상)이다.
TEST(ScreenSpaceReflectionsTemporal_SetupCutsWithoutHistory) {
    render::ScreenSpaceReflectionTemporalSetupInputs inputs = SetupInputs(false);
    const render::ScreenSpaceReflectionTemporalSetup cut =
        render::ComputeScreenSpaceReflectionTemporalSetup(inputs);
    CHECK(cut.flags == (render::ScreenSpaceReflectionTemporalFlagCut |
                        render::ScreenSpaceReflectionTemporalFlagNoVelocity));
    CHECK(Near(cut.historyUv.x, 1.0f) && Near(cut.historyUv.w, 1.0f));
    CHECK(Near(cut.screenPosAbsMax.x, 0.0f));
    CHECK(Near(cut.historyPreExposureCorrection, 1.0f));

    inputs.historyPresent = true;
    inputs.historyRectSize = IntVec2(0, 4);
    CHECK((render::ComputeScreenSpaceReflectionTemporalSetup(inputs).flags &
           render::ScreenSpaceReflectionTemporalFlagCut) != 0u);
    inputs.historyRectSize = IntVec2(4, 4);
    inputs.historyPreExposure = 0.0f;
    CHECK((render::ComputeScreenSpaceReflectionTemporalSetup(inputs).flags &
           render::ScreenSpaceReflectionTemporalFlagCut) != 0u);
}

// 크기가 맞지 않는 입력·사각형이 extent 밖이면 거부한다.
TEST(ScreenSpaceReflectionsTemporal_ReferenceRejectsBadInputs) {
    SystemAllocator allocator;
    TemporalTestInputs test(allocator);
    const render::ScreenSpaceReflectionTemporalSetup setup =
        render::ComputeScreenSpaceReflectionTemporalSetup(SetupInputs(true));
    CHECK(render::ComputeScreenSpaceReflectionTemporalReference(setup, test.Inputs(),
                                                                test.out.View()));
    render::ScreenSpaceReflectionTemporalReferenceInputs inputs = test.Inputs();
    inputs.deviceZ = inputs.deviceZ.Slice(0, 23);
    CHECK(!render::ComputeScreenSpaceReflectionTemporalReference(setup, inputs, test.out.View()));
    inputs = test.Inputs();
    inputs.history = Span<const Vec4>();
    CHECK(!render::ComputeScreenSpaceReflectionTemporalReference(setup, inputs, test.out.View()));
    render::ScreenSpaceReflectionTemporalSetup wide = setup;
    wide.rectSize = IntVec2(6, 4);
    CHECK(!render::ComputeScreenSpaceReflectionTemporalReference(wide, test.Inputs(),
                                                                 test.out.View()));
    // velocity 표지가 없는데 velocity가 비었으면 거부한다.
    render::ScreenSpaceReflectionTemporalSetup withVelocity = setup;
    withVelocity.flags &= ~render::ScreenSpaceReflectionTemporalFlagNoVelocity;
    CHECK(!render::ComputeScreenSpaceReflectionTemporalReference(withVelocity, test.Inputs(),
                                                                 test.out.View()));
}

// 고른 입력의 cut은 blend 1이라 출력 = 입력(양자화 noise 안)이고, 사각형 밖은 0이다. history가
// 상자(이웃 min·max) 밖이면 clamp되어 고른 입력과 같다.
TEST(ScreenSpaceReflectionsTemporal_ReferenceCutAndHistoryClamp) {
    SystemAllocator allocator;
    TemporalTestInputs test(allocator);
    const render::ScreenSpaceReflectionTemporalSetup cut =
        render::ComputeScreenSpaceReflectionTemporalSetup(SetupInputs(false));
    REQUIRE(
        render::ComputeScreenSpaceReflectionTemporalReference(cut, test.Inputs(), test.out.View()));
    for (usize index = 0; index < 24; ++index) {
        const Vec4& value = test.out[index];
        if (!InsideRect(index)) {
            CHECK(value.x == 0.0f && value.y == 0.0f && value.z == 0.0f && value.w == 0.0f);
            continue;
        }

        CHECK(Near(value.x, 0.25f, 1e-3f) && Near(value.y, 0.5f, 1e-3f) &&
              Near(value.z, 0.75f, 1e-3f) && Near(value.w, 0.5f));
    }

    for (Vec4& value : test.history) {
        value = Vec4(4.0f, 0.0f, 0.0f, 1.0f);
    }

    const render::ScreenSpaceReflectionTemporalSetup blended =
        render::ComputeScreenSpaceReflectionTemporalSetup(SetupInputs(true));
    REQUIRE(render::ComputeScreenSpaceReflectionTemporalReference(blended, test.Inputs(),
                                                                  test.out.View()));
    for (usize index = 0; index < 24; ++index) {
        if (InsideRect(index)) {
            const Vec4& value = test.out[index];
            CHECK(Near(value.x, 0.25f, 1e-3f) && Near(value.y, 0.5f, 1e-3f) &&
                  Near(value.z, 0.75f, 1e-3f) && Near(value.w, 0.5f));
        }
    }
}

// 거의 불투명한 알파(> 0.995)는 1이 된다(UE 254/255 처리).
TEST(ScreenSpaceReflectionsTemporal_ReferenceSnapsOpaqueAlpha) {
    SystemAllocator allocator;
    TemporalTestInputs test(allocator);
    for (Vec4& value : test.reflections) {
        value.w = 0.996f;
    }

    const render::ScreenSpaceReflectionTemporalSetup cut =
        render::ComputeScreenSpaceReflectionTemporalSetup(SetupInputs(false));
    REQUIRE(
        render::ComputeScreenSpaceReflectionTemporalReference(cut, test.Inputs(), test.out.View()));
    CHECK(test.out[1].w == 1.0f);
}

} // namespace screen_space_reflections_temporal_tests_file
