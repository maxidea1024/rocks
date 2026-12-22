#include <Renderer/SkyLightGpu.h>
#include <Renderer/SkyLightTimeSlice.h>
#include <TestSupport/Test.h>

// 실시간 sky light capture 시간 분할 상태 기계 시험이다(Docs/Design/Renderer 43.5e절 BW4 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp:1227–1440 상태 순서).
using namespace rocks;

namespace sky_light_time_slice_tests_file {

namespace {

using render::SkyLightTimeSliceTask;

constexpr uint32 TestCubeSize = 128;

struct Expected {
    SkyLightTimeSliceTask task;
    uint32 firstFace;
    uint32 faceCount;
    uint32 firstMip;
    uint32 mipCount;
};

bool Matches(const render::SkyLightTimeSliceWork& work, const Expected& expected) noexcept {
    if (work.task != expected.task) {
        return false;
    }

    if (work.task == SkyLightTimeSliceTask::Sky || work.task == SkyLightTimeSliceTask::Cloud) {
        return work.firstFace == expected.firstFace && work.faceCount == expected.faceCount;
    }

    if (work.task == SkyLightTimeSliceTask::Filter) {
        return work.firstFace == expected.firstFace && work.faceCount == expected.faceCount &&
               work.firstMip == expected.firstMip && work.mipCount == expected.mipCount;
    }

    return true;
}

} // namespace

// 첫 프레임은 모두 찍고(ready 0), 그 뒤 2면씩 16프레임 한 바퀴(하늘 3·구름 3·mip 1·mip 0 필터
// 3·mip 1–3 필터 3·mip 4–5·mip 6–7·irradiance)를 돌고 다음 프레임에 ready를 바꾼다(128 cube — mip
// 8개).
TEST(SkyLightTimeSlice_CycleFollowsTheUnrealStateOrder) {
    const uint32 mips = render::SkyLightCubeMipCount(TestCubeSize);
    REQUIRE(mips == 8);
    render::SkyLightTimeSliceState state;
    const render::SkyLightTimeSliceSettings settings;
    const render::SkyLightTimeSliceWork first =
        render::AdvanceSkyLightTimeSlice(state, settings, TestCubeSize, mips);
    CHECK(first.task == SkyLightTimeSliceTask::Full);
    CHECK(!first.swapped);
    CHECK(state.readyIndex == 0);

    const Expected cycle[] = {{SkyLightTimeSliceTask::Sky, 0, 2, 0, 0},
                              {SkyLightTimeSliceTask::Sky, 2, 2, 0, 0},
                              {SkyLightTimeSliceTask::Sky, 4, 2, 0, 0},
                              {SkyLightTimeSliceTask::Cloud, 0, 2, 0, 0},
                              {SkyLightTimeSliceTask::Cloud, 2, 2, 0, 0},
                              {SkyLightTimeSliceTask::Cloud, 4, 2, 0, 0},
                              {SkyLightTimeSliceTask::CaptureMips, 0, 0, 0, 0},
                              {SkyLightTimeSliceTask::Filter, 0, 2, 0, 1},
                              {SkyLightTimeSliceTask::Filter, 2, 2, 0, 1},
                              {SkyLightTimeSliceTask::Filter, 4, 2, 0, 1},
                              {SkyLightTimeSliceTask::Filter, 0, 6, 1, 1},
                              {SkyLightTimeSliceTask::Filter, 0, 6, 2, 1},
                              {SkyLightTimeSliceTask::Filter, 0, 6, 3, 1},
                              {SkyLightTimeSliceTask::Filter, 0, 6, 4, 2},
                              {SkyLightTimeSliceTask::Filter, 0, 6, 6, 2},
                              {SkyLightTimeSliceTask::Irradiance, 0, 0, 0, 0}};
    for (uint32 lap = 0; lap < 2; ++lap) {
        for (usize frame = 0; frame < sizeof(cycle) / sizeof(cycle[0]); ++frame) {
            const render::SkyLightTimeSliceWork work =
                render::AdvanceSkyLightTimeSlice(state, settings, TestCubeSize, mips);
            CHECK(Matches(work, cycle[frame]));
            // 둘째 바퀴의 첫 프레임에 바꾼다(첫 바퀴는 모두 찍은 cube를 이어 쓴다).
            CHECK(work.swapped == (lap == 1 && frame == 0));
        }
    }

    CHECK(state.readyIndex == 1);
    const render::SkyLightTimeSliceWork next =
        render::AdvanceSkyLightTimeSlice(state, settings, TestCubeSize, mips);
    CHECK(next.swapped);
    CHECK(state.readyIndex == 0);
}

// 면 수는 1–6으로 자른다: 6이면 하늘 상태가 한 프레임, 1이면 여섯 프레임, 0은 1, 9는 6이다.
TEST(SkyLightTimeSlice_FacesPerFrameClamps) {
    const uint32 mips = render::SkyLightCubeMipCount(TestCubeSize);
    const uint32 requested[] = {6, 1, 0, 9};
    const uint32 skyFrames[] = {1, 6, 6, 1};
    for (usize index = 0; index < 4; ++index) {
        render::SkyLightTimeSliceState state;
        render::SkyLightTimeSliceSettings settings;
        settings.facesPerFrame = requested[index];
        (void)render::AdvanceSkyLightTimeSlice(state, settings, TestCubeSize, mips);
        uint32 sky = 0;
        uint32 faces = 0;
        for (;;) {
            const render::SkyLightTimeSliceWork work =
                render::AdvanceSkyLightTimeSlice(state, settings, TestCubeSize, mips);
            if (work.task != SkyLightTimeSliceTask::Sky) {
                break;
            }

            CHECK(work.firstFace == faces);
            faces += work.faceCount;
            ++sky;
        }

        CHECK(sky == skyFrames[index]);
        CHECK(faces == 6);
    }
}

// 끄면 매 프레임 모두 찍고 ready 0이다. 크기가 바뀌면 한 바퀴 중간이어도 모두 찍고 다시 시작한다.
TEST(SkyLightTimeSlice_DisabledAndResizedCaptureFully) {
    const uint32 mips = render::SkyLightCubeMipCount(TestCubeSize);
    render::SkyLightTimeSliceState state;
    render::SkyLightTimeSliceSettings off;
    off.enabled = false;
    for (uint32 frame = 0; frame < 3; ++frame) {
        CHECK(render::AdvanceSkyLightTimeSlice(state, off, TestCubeSize, mips).task ==
              SkyLightTimeSliceTask::Full);
        CHECK(state.readyIndex == 0);
    }

    const render::SkyLightTimeSliceSettings on;
    CHECK(render::AdvanceSkyLightTimeSlice(state, on, TestCubeSize, mips).task ==
          SkyLightTimeSliceTask::Full);
    for (uint32 frame = 0; frame < 20; ++frame) {
        (void)render::AdvanceSkyLightTimeSlice(state, on, TestCubeSize, mips);
    }

    REQUIRE(state.readyIndex == 1);
    const uint32 smaller = TestCubeSize / 2;
    const render::SkyLightTimeSliceWork resized =
        render::AdvanceSkyLightTimeSlice(state, on, smaller, render::SkyLightCubeMipCount(smaller));
    CHECK(resized.task == SkyLightTimeSliceTask::Full);
    CHECK(state.readyIndex == 0);
    CHECK(
        render::AdvanceSkyLightTimeSlice(state, on, smaller, render::SkyLightCubeMipCount(smaller))
            .task == SkyLightTimeSliceTask::Sky);
}

// 16 cube(mip 5개 — 마지막 mip 4)는 mip 4만 필터하고 mip 6 상태는 일이 없다(UE LastMipLevel 조건).
TEST(SkyLightTimeSlice_SmallCubeSkipsMissingMips) {
    constexpr uint32 Size = 16;
    const uint32 mips = render::SkyLightCubeMipCount(Size);
    REQUIRE(mips == 5);
    render::SkyLightTimeSliceState state;
    const render::SkyLightTimeSliceSettings settings;
    (void)render::AdvanceSkyLightTimeSlice(state, settings, Size, mips);
    render::SkyLightTimeSliceWork works[16];
    for (render::SkyLightTimeSliceWork& work : works) {
        work = render::AdvanceSkyLightTimeSlice(state, settings, Size, mips);
    }

    CHECK(Matches(works[13], {SkyLightTimeSliceTask::Filter, 0, 6, 4, 1}));
    CHECK(works[14].task == SkyLightTimeSliceTask::Idle);
    CHECK(works[15].task == SkyLightTimeSliceTask::Irradiance);
}

} // namespace sky_light_time_slice_tests_file
