#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <AnimationTools/AnimationBlendPlacement.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 끌어 온 클립을 놓는 자리의 시험이다(Docs/Design/AnimationBlend 10.5.4, 10.10절).
using namespace rocks;
namespace animation_blend_placement_tests_file {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 가짜 에셋 id다.
constexpr uint64 Old = 0xC1;
constexpr uint64 First = 0xC2;
constexpr uint64 Second = 0xC3;

AnimationBlendDraftClip MakeClip(uint64 id, AdditiveType type = AdditiveType::None) noexcept {
    AnimationBlendDraftClip clip;
    clip.asset.value = Guid{0, id};
    clip.length = 1.0;
    clip.additiveType = type;
    return clip;
}

AnimationBlendPlacedClip Unmeasured(uint64 id) noexcept {
    AnimationBlendPlacedClip clip;
    clip.clip = MakeClip(id);
    return clip;
}

AnimationBlendPlacedClip Measured(uint64 id, float x) noexcept {
    AnimationBlendPlacedClip clip = Unmeasured(id);
    clip.measured[0] = x;
    return clip;
}

AnimationBlendAxis MakeAxis(float min, float max, uint32 divisions, bool snapToGrid = false,
                            bool wrapInput = false) noexcept {
    AnimationBlendAxis axis;
    axis.min = min;
    axis.max = max;
    axis.gridDivisions = divisions;
    axis.snapToGrid = snapToGrid;
    axis.wrapInput = wrapInput;
    return axis;
}

template <class T, usize Count>
Span<const T> ViewOf(const T (&values)[Count]) noexcept {
    return Span<const T>(values, Count);
}

// 초안에 클립을 놓고 결과를 본다. 처음 표본은 모두 Old를 쓴다.
struct PlacementScene {
    PlacementScene() noexcept : draft(allocator) {
    }

    bool Fill(Span<const AnimationBlendAxis> axes, Span<const Vec2> positions) noexcept {
        Array<AnimationBlendSample> samples(allocator);
        for (const Vec2& position : positions) {
            AnimationBlendSample sample;
            sample.position = position;
            sample.clip = 0;
            if (!samples.TryPushBack(sample)) {
                return false;
            }
        }

        const AnimationBlendDraftClip clips[] = {MakeClip(Old)};
        AnimationBlendDraftInput input;
        input.axes = axes;
        input.samples = samples.View();
        input.clips = ViewOf(clips);
        return draft.Read(input).IsOk();
    }

    bool FillOne(const AnimationBlendAxis& axis, Span<const float> values) noexcept {
        Array<Vec2> positions(allocator);
        for (const float value : values) {
            if (!positions.TryPushBack(Vec2(value, 0.0f))) {
                return false;
            }
        }

        return Fill(Span<const AnimationBlendAxis>(&axis, 1), positions.View());
    }

    Result<void> Place(Span<const AnimationBlendPlacedClip> clips, Vec2 position,
                       uint32 sample = AnimationBlendNoIndex) noexcept {
        AnimationBlendPlacement placement;
        placement.clips = clips;
        placement.position = position;
        placement.sample = sample;
        return PlaceAnimationBlendClips(draft, placement, placed);
    }

    Vec2 At(usize sample) const noexcept {
        return sample < draft.Samples().Size() ? draft.Samples()[sample].position
                                               : Vec2(-1000.0f, -1000.0f);
    }

    uint64 ClipOf(usize sample) const noexcept {
        return draft.Clips()[draft.Samples()[sample].clip].asset.value.low;
    }

    SystemAllocator allocator;
    AnimationBlendDraft draft;
    AnimationBlendPlaced placed;
};

} // namespace

// 하나를 표본 위에 놓으면 클립만 바꾼다. 자리가 같은 표본이 포인터 아래의 것보다 먼저다.
TEST(AnimationBlendPlacement_ReplacesOne) {
    PlacementScene scene;
    const float values[] = {0.0f, 200.0f, 600.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 600.0f, 6), ViewOf(values)));
    // 바꿀 때는 잰 값을 보지 않는다.
    const AnimationBlendPlacedClip clips[] = {Measured(First, 300.0f)};
    REQUIRE(scene.Place(ViewOf(clips), Vec2(210.0f, 0.0f), 1));
    CHECK(scene.placed.replaced == 1 && scene.placed.firstAdded == AnimationBlendNoIndex);
    CHECK(scene.draft.Samples().Size() == 3);
    CHECK(scene.ClipOf(1) == First && scene.At(1) == Vec2(200.0f, 0.0f));

    REQUIRE(scene.Place(ViewOf(clips), Vec2(600.0f, 5.0f), 1));
    CHECK(scene.placed.replaced == 2 && scene.ClipOf(2) == First);

    // 여럿이면 바꾸지 않고 더한다.
    const AnimationBlendPlacedClip both[] = {Unmeasured(First), Unmeasured(Second)};
    REQUIRE(scene.Place(ViewOf(both), Vec2(200.0f, 0.0f), 1));
    CHECK(scene.placed.replaced == AnimationBlendNoIndex && scene.placed.firstAdded == 3);
    CHECK(scene.draft.Samples().Size() == 5);
    CHECK(scene.At(3) == Vec2(100.0f, 0.0f) && scene.At(4) == Vec2(300.0f, 0.0f));
    CHECK(scene.ClipOf(3) == First && scene.ClipOf(4) == Second);
}

// 빈 눈금은 칸 수로 가까운 것부터, 같으면 x, y의 순으로 작은 것부터다.
TEST(AnimationBlendPlacement_FindsNearestLines) {
    PlacementScene scene;
    const AnimationBlendAxis axes[] = {MakeAxis(0.0f, 4.0f, 4), MakeAxis(0.0f, 40.0f, 4)};
    const Vec2 middle[] = {Vec2(2.0f, 20.0f)};
    REQUIRE(scene.Fill(ViewOf(axes), ViewOf(middle)));
    const AnimationBlendPlacedClip clips[] = {Unmeasured(First), Unmeasured(First),
                                              Unmeasured(First), Unmeasured(First),
                                              Unmeasured(First), Unmeasured(First)};
    REQUIRE(scene.Place(ViewOf(clips), middle[0]));
    CHECK(scene.At(1) == Vec2(1.0f, 20.0f));
    CHECK(scene.At(2) == Vec2(2.0f, 10.0f));
    CHECK(scene.At(3) == Vec2(2.0f, 30.0f));
    CHECK(scene.At(4) == Vec2(3.0f, 20.0f));
    // 대각선이 두 칸 떨어진 것보다 가깝다.
    CHECK(scene.At(5) == Vec2(1.0f, 10.0f) && scene.At(6) == Vec2(1.0f, 30.0f));

    const Vec2 corner[] = {Vec2(4.0f, 40.0f)};
    REQUIRE(scene.Fill(ViewOf(axes), ViewOf(corner)));
    REQUIRE(scene.Place(Span<const AnimationBlendPlacedClip>(clips, 2), corner[0]));
    CHECK(scene.At(1) == Vec2(3.0f, 40.0f) && scene.At(2) == Vec2(4.0f, 30.0f));
}

// 눈금 사이에 있으면 가까운 쪽이고, 나누어떨어지지 않는 눈금에서도 양쪽의 거리가 같다.
TEST(AnimationBlendPlacement_MeasuresLineDistance) {
    PlacementScene scene;
    const AnimationBlendPlacedClip clips[] = {Unmeasured(First), Unmeasured(Second)};
    const float between[] = {230.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 600.0f, 6), ViewOf(between)));
    REQUIRE(scene.Place(ViewOf(clips), Vec2(230.0f, 0.0f)));
    CHECK(scene.At(1) == Vec2(200.0f, 0.0f) && scene.At(2) == Vec2(300.0f, 0.0f));

    for (uint32 divisions = 3; divisions < 60; ++divisions) {
        const AnimationBlendAxis axis = MakeAxis(-1.0f, 1.3f, divisions);
        const auto line = [&](uint32 index) noexcept {
            return static_cast<float>(-1.0 + static_cast<double>(index) *
                                                 (static_cast<double>(1.3f) + 1.0) /
                                                 static_cast<double>(divisions));
        };
        const float taken[] = {line(1)};
        REQUIRE(scene.FillOne(axis, ViewOf(taken)));
        REQUIRE(scene.Place(ViewOf(clips), Vec2(taken[0], 0.0f)));
        CHECK(scene.At(1) == Vec2(line(0), 0.0f) && scene.At(2) == Vec2(line(2), 0.0f));
        CHECK(scene.draft.Axes()[0].gridDivisions == divisions);
    }
}

// 멀리 있는 마지막 빈 자리까지 찾고, 없으면 실패한다.
TEST(AnimationBlendPlacement_FillsWholeGrid) {
    PlacementScene scene;
    const float values[] = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 10.0f, 10), ViewOf(values)));
    const AnimationBlendPlacedClip clips[] = {Unmeasured(First), Unmeasured(Second)};
    REQUIRE(scene.Place(Span<const AnimationBlendPlacedClip>(clips, 1), Vec2(0.0f, 0.0f),
                        AnimationBlendNoIndex));
    // 하나는 같은 자리의 표본을 바꾼다. 둘째부터가 빈 자리를 찾는다.
    CHECK(scene.placed.replaced == 0);

    REQUIRE(scene.FillOne(MakeAxis(0.0f, 10.0f, 10), ViewOf(values)));
    CHECK(scene.Place(ViewOf(clips), Vec2(0.0f, 0.0f)).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.At(10) == Vec2(10.0f, 0.0f) && scene.placed.blocker == AnimationBlendNoIndex);

    // 눈금이 없는 축에서는 찾지 못한다. 빈 자리에는 놓는다.
    const float one[] = {1.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 10.0f, 0), ViewOf(one)));
    CHECK(scene.Place(ViewOf(clips), Vec2(1.0f, 0.0f)).Error() == ErrorCode::NotReady);
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 10.0f, 0), ViewOf(one)));
    CHECK(scene.Place(Span<const AnimationBlendPlacedClip>(clips, 1), Vec2(2.0f, 0.0f)));
}

// 잰 값은 놓은 자리보다 먼저이고 옮기지 않는다.
TEST(AnimationBlendPlacement_KeepsMeasuredValues) {
    PlacementScene scene;
    const float values[] = {0.0f, 200.0f};
    const AnimationBlendAxis axis = MakeAxis(0.0f, 600.0f, 6);
    REQUIRE(scene.FillOne(axis, ViewOf(values)));
    const AnimationBlendPlacedClip fits[] = {Measured(First, 290.0f), Measured(Second, 850.0f)};
    REQUIRE(scene.Place(ViewOf(fits), Vec2(100.0f, 0.0f)));
    CHECK(scene.At(2) == Vec2(290.0f, 0.0f) && scene.At(3) == Vec2(850.0f, 0.0f));
    CHECK(scene.draft.Axes()[0].max == 900.0f && scene.draft.Axes()[0].gridDivisions == 9);

    const AnimationBlendPlacedClip taken[] = {Measured(First, 200.0f)};
    REQUIRE(scene.FillOne(axis, ViewOf(values)));
    CHECK(scene.Place(ViewOf(taken), Vec2(100.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.placed.blocker == 1 && scene.placed.failedClip == 0);

    // 함께 놓은 앞의 클립에 막힐 수도 있다.
    const AnimationBlendPlacedClip twins[] = {Measured(First, 300.0f), Measured(Second, 300.0f)};
    REQUIRE(scene.FillOne(axis, ViewOf(values)));
    CHECK(scene.Place(ViewOf(twins), Vec2(100.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.placed.firstAdded == 2 && scene.placed.blocker == 2);
    CHECK(scene.placed.failedClip == 1);
}

// 붙이는 축이면 잰 값도 눈금에 붙이고, 감싸는 축이면 먼저 감싼다.
TEST(AnimationBlendPlacement_SnapsMeasuredValues) {
    PlacementScene scene;
    const float values[] = {0.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 600.0f, 6, true), ViewOf(values)));
    const AnimationBlendPlacedClip outside[] = {Measured(First, 290.0f), Measured(Second, 690.0f)};
    REQUIRE(scene.Place(ViewOf(outside), Vec2(100.0f, 0.0f)));
    CHECK(scene.At(1) == Vec2(300.0f, 0.0f) && scene.At(2) == Vec2(700.0f, 0.0f));
    CHECK(scene.draft.Axes()[0].max == 700.0f && scene.draft.Axes()[0].gridDivisions == 7);

    REQUIRE(scene.FillOne(MakeAxis(-180.0f, 180.0f, 4, true, true), ViewOf(values)));
    const AnimationBlendPlacedClip around[] = {Measured(First, 260.0f)};
    REQUIRE(scene.Place(ViewOf(around), Vec2(0.0f, 0.0f)));
    // 자리가 같은 표본이 있으면 바꾸므로 더한 것이 없다.
    CHECK(scene.placed.replaced == 0);
    REQUIRE(scene.Place(ViewOf(around), Vec2(50.0f, 0.0f)));
    CHECK(scene.At(1) == Vec2(-90.0f, 0.0f) && scene.draft.Axes()[0].max == 180.0f);
}

// 눈금 위의 값이 float로 줄면서 조금 커져도 한 칸만 넓힌다.
TEST(AnimationBlendPlacement_ExpandsOneCell) {
    PlacementScene scene;
    const float values[] = {0.0f};
    for (uint32 divisions = 1; divisions < 100; ++divisions) {
        REQUIRE(scene.FillOne(MakeAxis(0.0f, 1.0f, divisions, true), ViewOf(values)));
        const float width = 1.0f / static_cast<float>(divisions);
        const AnimationBlendPlacedClip clips[] = {Measured(First, 1.0f + width)};
        REQUIRE(scene.Place(ViewOf(clips), Vec2(0.5f, 0.0f)));
        CHECK(scene.draft.Axes()[0].gridDivisions == divisions + 1);
        CHECK(scene.At(1).x == scene.draft.Axes()[0].max);
    }
}

// 한 축만 재면 다른 축에서만 빈 자리를 찾는다.
TEST(AnimationBlendPlacement_SearchesUnmeasuredAxis) {
    PlacementScene scene;
    const AnimationBlendAxis axes[] = {MakeAxis(0.0f, 4.0f, 4), MakeAxis(0.0f, 4.0f, 4)};
    const Vec2 positions[] = {Vec2(2.0f, 2.0f), Vec2(2.0f, 1.0f)};
    REQUIRE(scene.Fill(ViewOf(axes), ViewOf(positions)));
    const AnimationBlendPlacedClip clips[] = {Measured(First, 2.0f), Measured(Second, 2.0f),
                                              Measured(First, 2.0f)};
    REQUIRE(scene.Place(ViewOf(clips), Vec2(0.0f, 2.0f)));
    CHECK(scene.At(2) == Vec2(2.0f, 3.0f) && scene.At(3) == Vec2(2.0f, 0.0f));
    CHECK(scene.At(4) == Vec2(2.0f, 4.0f));
    CHECK(scene.Place(Span<const AnimationBlendPlacedClip>(clips, 1), Vec2(0.0f, 2.0f)).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(AnimationBlendPlacement_RejectsBadInput) {
    PlacementScene scene;
    const float values[] = {0.0f};
    const AnimationBlendAxis axis = MakeAxis(0.0f, 600.0f, 6);
    REQUIRE(scene.FillOne(axis, ViewOf(values)));
    const AnimationBlendPlacedClip clips[] = {Unmeasured(First)};
    const float bad = platform::PlatformMath::QuietNaN<float>();
    CHECK(scene.Place({}, Vec2(100.0f, 0.0f)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Place(ViewOf(clips), Vec2(bad, 0.0f)).Error() == ErrorCode::InvalidArgument);
    // 축이 하나면 y는 보지 않는다.
    CHECK(scene.Place(ViewOf(clips), Vec2(100.0f, bad)));
    CHECK(scene.At(1) == Vec2(100.0f, 0.0f));

    AnimationBlendPlacedClip additive = Unmeasured(Second);
    additive.clip.additiveType = AdditiveType::LocalSpace;
    CHECK(scene.Place(Span<const AnimationBlendPlacedClip>(&additive, 1), Vec2(300.0f, 0.0f))
              .Error() == ErrorCode::TypeMismatch);

    // 범위를 쓸 수 없는 축에는 더하지 못해도 바꿀 수는 있다.
    REQUIRE(scene.FillOne(MakeAxis(600.0f, 0.0f, 6), ViewOf(values)));
    CHECK(scene.Place(ViewOf(clips), Vec2(100.0f, 0.0f)).Error() == ErrorCode::NotReady);
    CHECK(scene.Place(ViewOf(clips), Vec2(100.0f, 0.0f), 0) && scene.placed.replaced == 0);

    REQUIRE(scene.Fill({}, {}));
    CHECK(scene.Place(ViewOf(clips), Vec2(100.0f, 0.0f)).Error() == ErrorCode::NotReady);
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_blend_placement_tests_file
