#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 블렌드 초안 시험이다(Docs/Design/AnimationBlend 10.3, 10.10절). 에셋 없이 배열로 블렌드를 만든다.
// 견주는 값은 모두 float로 정확하다.
using namespace rocks;
namespace animation_blend_draft_tests_file {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 가짜 에셋 id다.
constexpr uint64 Idle = 0xB1;
constexpr uint64 Walk = 0xB2;
constexpr uint64 Run = 0xB3;
constexpr uint64 Fresh = 0xB4;

float NaN() noexcept {
    return static_cast<float>(platform::PlatformMath::QuietNaN<double>());
}

AnimationBlendDraftClip MakeClip(uint64 id, double length = 1.0,
                                 AdditiveType type = AdditiveType::None) noexcept {
    AnimationBlendDraftClip clip;
    clip.asset.value = Guid{0, id};
    clip.length = length;
    clip.additiveType = type;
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

AnimationBlendSample MakeSample(float x, float y = 0.0f, uint32 clip = 0) noexcept {
    AnimationBlendSample sample;
    sample.position = Vec2(x, y);
    sample.clip = clip;
    return sample;
}

// 초안과 그 입력이다. 기본은 속도 축 하나(0–600, 6칸)에 Idle 0, Walk 200, Run 600이다.
struct BlendDraftScene {
    BlendDraftScene() noexcept
        : axes(allocator), samples(allocator), clips(allocator), draft(allocator) {
        ready = axes.TryPushBack(MakeAxis(0.0f, 600.0f, 6)).IsOk() &&
                clips.TryPushBack(MakeClip(Idle)).IsOk() &&
                clips.TryPushBack(MakeClip(Walk)).IsOk() &&
                clips.TryPushBack(MakeClip(Run)).IsOk() && Add(MakeSample(0.0f, 0.0f, 0)) &&
                Add(MakeSample(200.0f, 0.0f, 1)) && Add(MakeSample(600.0f, 0.0f, 2)) && Read();
    }

    bool Add(const AnimationBlendSample& sample) noexcept {
        return samples.TryPushBack(sample).IsOk();
    }

    // 축 둘과 표본들로 바꾼다. 표본은 모두 Idle을 쓴다.
    bool Fill(const AnimationBlendAxis& x, const AnimationBlendAxis& y,
              Span<const Vec2> positions) noexcept {
        axes.Clear();
        samples.Clear();
        bool filled = axes.TryPushBack(x).IsOk() && axes.TryPushBack(y).IsOk();
        for (const Vec2& position : positions) {
            filled = filled && Add(MakeSample(position.x, position.y));
        }

        return filled && Read();
    }

    bool FillOne(const AnimationBlendAxis& axis, Span<const float> positions) noexcept {
        axes.Clear();
        samples.Clear();
        bool filled = axes.TryPushBack(axis).IsOk();
        for (const float position : positions) {
            filled = filled && Add(MakeSample(position));
        }

        return filled && Read();
    }

    Result<void> ReadInto(AnimationBlendDraft& target) const noexcept {
        AnimationBlendDraftInput input;
        input.axes = axes.View();
        input.samples = samples.View();
        input.clips = clips.View();
        input.useGrid = useGrid;
        return target.Read(input);
    }

    bool Read() noexcept {
        return ReadInto(draft).IsOk();
    }

    Result<void> MoveOne(uint32 sample, Vec2 position) noexcept {
        const AnimationBlendSampleMove moves[] = {{sample, position}};
        return draft.MoveSamples(Span<const AnimationBlendSampleMove>(moves, 1));
    }

    Vec2 At(usize sample) const noexcept {
        return sample < draft.Samples().Size() ? draft.Samples()[sample].position
                                               : Vec2(-1.0f, -1.0f);
    }

    bool AxisIs(usize axis, float min, float max, uint32 divisions) const noexcept {
        const AnimationBlendAxis& value = draft.Axes()[axis];
        return value.min == min && value.max == max && value.gridDivisions == divisions;
    }

    SystemAllocator allocator;
    Array<AnimationBlendAxis> axes;
    Array<AnimationBlendSample> samples;
    Array<AnimationBlendDraftClip> clips;
    AnimationBlendDraft draft;
    bool useGrid = false;
    bool ready = false;
};

template <class T, usize Count>
Span<const T> ViewOf(const T (&values)[Count]) noexcept {
    return Span<const T>(values, Count);
}

// 표본이 쓰는 클립의 id다. 없는 번호면 0이다.
uint64 ClipOf(const AnimationBlendDraft& draft, usize sample) noexcept {
    const uint32 clip = draft.Samples()[sample].clip;
    return clip < draft.Clips().Size() ? draft.Clips()[clip].asset.value.low : 0;
}

} // namespace

// 읽은 그대로 마무리하면 바뀌는 것이 없다.
TEST(AnimationBlendDraft_ReadsAndKeeps) {
    BlendDraftScene scene;
    REQUIRE(scene.ready && scene.draft.Finish());
    CHECK(scene.AxisIs(0, 0.0f, 600.0f, 6) && scene.draft.Samples().Size() == 3 &&
          scene.draft.Clips().Size() == 3);
    CHECK(scene.At(1) == Vec2(200.0f, 0.0f) && ClipOf(scene.draft, 1) == Walk);
}

// 표본을 넣고 바꾸고 지울 때 클립의 배열과 번호가 맞는다.
TEST(AnimationBlendDraft_KeepsClips) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    // 있는 클립은 다시 넣지 않는다.
    auto again = scene.draft.AddSample(MakeSample(100.0f), MakeClip(Walk));
    REQUIRE(again && again.Value() == 3 && scene.draft.Clips().Size() == 3);
    auto fresh = scene.draft.AddSample(MakeSample(300.0f), MakeClip(Fresh));
    REQUIRE(fresh && fresh.Value() == 4 && scene.draft.Clips().Size() == 4);
    CHECK(ClipOf(scene.draft, 3) == Walk && ClipOf(scene.draft, 4) == Fresh);

    // Idle을 쓰던 표본이 Run을 쓰면 Idle은 마무리에서 빠지고 번호가 당겨진다.
    REQUIRE(scene.draft.ReplaceClip(0, MakeClip(Run)) && scene.draft.Finish());
    CHECK(scene.draft.Clips().Size() == 3 && ClipOf(scene.draft, 0) == Run &&
          ClipOf(scene.draft, 1) == Walk && ClipOf(scene.draft, 4) == Fresh);
    CHECK(scene.At(0) == Vec2(0.0f, 0.0f));

    // 같은 번호를 두 번 주어도 한 번만 지운다.
    const uint32 removed[] = {1, 3, 1};
    REQUIRE(scene.draft.RemoveSamples(ViewOf(removed)) && scene.draft.Finish());
    CHECK(scene.draft.Samples().Size() == 3 && scene.draft.Clips().Size() == 2);
    CHECK(ClipOf(scene.draft, 0) == Run && ClipOf(scene.draft, 1) == Run &&
          ClipOf(scene.draft, 2) == Fresh);

    const uint32 rest[] = {0, 1, 2};
    REQUIRE(scene.draft.RemoveSamples(ViewOf(rest)) && scene.draft.Finish());
    CHECK(scene.draft.Samples().IsEmpty() && scene.draft.Clips().IsEmpty());
}

// 없는 클립을 가리키던 표본은 새로 넣은 클립을 받지 않는다. 같은 클립이 둘이면 앞의 것으로 모은다.
TEST(AnimationBlendDraft_KeepsMissingClip) {
    BlendDraftScene scene;
    REQUIRE(scene.ready && scene.clips.TryPushBack(MakeClip(Idle)));
    scene.samples[1].clip = 4;
    scene.samples[2].clip = 3;
    REQUIRE(scene.Read() && scene.draft.AddSample(MakeSample(300.0f), MakeClip(Fresh)));
    REQUIRE(scene.draft.Finish());
    CHECK(scene.draft.Clips().Size() == 2 && ClipOf(scene.draft, 0) == Idle &&
          ClipOf(scene.draft, 1) == 0 && ClipOf(scene.draft, 2) == Idle &&
          ClipOf(scene.draft, 3) == Fresh);
}

// 잘못된 인자는 거절하고 초안을 그대로 둔다.
TEST(AnimationBlendDraft_RejectsBadValues) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    const AnimationBlendDraftClip clip = MakeClip(Fresh);
    AnimationBlendDraft& draft = scene.draft;
    constexpr ErrorCode Bad = ErrorCode::InvalidArgument;
    CHECK(draft.AddSample(MakeSample(NaN()), clip).Error() == Bad);
    CHECK(draft.AddSample(MakeSample(100.0f), MakeClip(0)).Error() == Bad);
    CHECK(draft.AddSample(MakeSample(100.0f), MakeClip(Fresh, -1.0)).Error() == Bad);
    CHECK(draft.AddSample(MakeSample(100.0f), MakeClip(Fresh, NaN())).Error() == Bad);
    AnimationBlendDraftClip stopped = clip;
    stopped.rateScale = 0.0f;
    CHECK(draft.AddSample(MakeSample(100.0f), stopped).Error() == Bad);
    CHECK(draft.ReplaceClip(0, stopped).Error() == Bad &&
          draft.ReplaceClip(3, clip).Error() == Bad);
    AnimationBlendSample sample = MakeSample(100.0f);
    sample.rateScale = 0.0f;
    CHECK(draft.AddSample(sample, clip).Error() == Bad &&
          draft.SetSample(0, sample).Error() == Bad);
    sample.rateScale = 1.0f;
    sample.useSingleFrame = true;
    sample.singleFrameTime = 1.5f;
    CHECK(draft.AddSample(sample, clip).Error() == Bad &&
          draft.SetSample(0, sample).Error() == Bad);
    sample.singleFrameTime = -0.5f;
    CHECK(draft.AddSample(sample, clip).Error() == Bad &&
          draft.SetSample(0, sample).Error() == Bad);
    sample.singleFrameTime = 0.5f;
    CHECK(draft.SetSample(3, sample).Error() == Bad);
    CHECK(scene.MoveOne(3, Vec2(1.0f, 0.0f)).Error() == Bad);
    CHECK(scene.MoveOne(0, Vec2(NaN(), 0.0f)).Error() == Bad);
    const uint32 missing[] = {0, 3};
    CHECK(draft.RemoveSamples(ViewOf(missing)).Error() == Bad);
    CHECK(draft.SetAxis(1, MakeAxis(0.0f, 1.0f, 1)).Error() == Bad);

    CHECK(draft.AddSample(MakeSample(200.0f), clip).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddSample(MakeSample(200.00005f), clip).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.MoveOne(0, Vec2(600.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);

    CHECK(scene.AxisIs(0, 0.0f, 600.0f, 6) && draft.Samples().Size() == 3 &&
          draft.Clips().Size() == 3 && scene.At(0) == Vec2(0.0f, 0.0f));
}

// 가산 종류는 나머지 표본과 같아야 한다. 하나뿐인 표본의 클립은 종류를 바꿀 수 있다.
TEST(AnimationBlendDraft_ChecksAdditiveType) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    const AnimationBlendDraftClip additive = MakeClip(Fresh, 1.0, AdditiveType::LocalSpace);
    CHECK(scene.draft.AddSample(MakeSample(100.0f), additive).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.draft.ReplaceClip(0, additive).Error() == ErrorCode::TypeMismatch);
    const uint32 removed[] = {1, 2};
    REQUIRE(scene.draft.RemoveSamples(ViewOf(removed)));
    CHECK(scene.draft.ReplaceClip(0, additive));
    CHECK(scene.draft.AddSample(MakeSample(100.0f), MakeClip(Walk)).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(scene.draft.AddSample(MakeSample(100.0f), additive));

    // 로드하지 못한 클립의 종류는 모르므로 비교하지 않는다. 섞인 에셋은 하나씩 고칠 수 있다.
    scene.clips[0].length = -1.0;
    scene.clips[1].additiveType = AdditiveType::LocalSpace;
    REQUIRE(scene.Read());
    CHECK(scene.draft.AddSample(MakeSample(100.0f), additive));
    CHECK(scene.draft.ReplaceClip(2, additive));
    CHECK(scene.draft.ReplaceClip(1, MakeClip(Walk)).Error() == ErrorCode::TypeMismatch);
}

// 한 장의 시간: 새 클립이 짧으면 끝으로 자른다. 그대로 둔 칸은 보지 않는다.
TEST(AnimationBlendDraft_SetsSample) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    AnimationBlendSample value = MakeSample(NaN(), NaN(), 9);
    value.rateScale = -2.0f;
    value.useSingleFrame = true;
    value.singleFrameTime = 0.75f;
    value.includeInAnalyzeAll = false;
    REQUIRE(scene.draft.SetSample(1, value));
    const AnimationBlendSample changed = scene.draft.Samples()[1];
    CHECK(changed.clip == 1 && changed.position == Vec2(200.0f, 0.0f) &&
          changed.rateScale == -2.0f && changed.useSingleFrame &&
          changed.singleFrameTime == 0.75f && !changed.includeInAnalyzeAll);
    REQUIRE(scene.draft.ReplaceClip(1, MakeClip(Fresh, 0.5)));
    CHECK(scene.draft.Samples()[1].singleFrameTime == 0.5f &&
          scene.draft.Samples()[1].rateScale == -2.0f);

    scene.samples[0].rateScale = 0.0f;
    scene.samples[0].singleFrameTime = 5.0f;
    REQUIRE(scene.Read());
    AnimationBlendSample broken = scene.samples[0];
    broken.rateScale = 1.0f;
    REQUIRE(scene.draft.SetSample(0, broken));
    broken.singleFrameTime = 1.0f;
    CHECK(scene.draft.SetSample(0, broken));

    // 길이를 모르는 클립이면 끝은 보지 않는다.
    scene.clips[0].length = -1.0;
    scene.samples[0].useSingleFrame = true;
    broken.useSingleFrame = true;
    REQUIRE(scene.Read());
    broken.singleFrameTime = 9.0f;
    CHECK(scene.draft.SetSample(0, broken));
    broken.singleFrameTime = -1.0f;
    CHECK(scene.draft.SetSample(0, broken).Error() == ErrorCode::InvalidArgument);
}

// 한 장을 켜면 남아 있던 시간을 클립 안으로 자른다. 끈 동안에는 유한하기만 하면 된다.
TEST(AnimationBlendDraft_TurnsOnSingleFrame) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    AnimationBlendSample value = scene.draft.Samples()[0];
    value.singleFrameTime = 5.0f;
    REQUIRE(scene.draft.SetSample(0, value));
    value.useSingleFrame = true;
    REQUIRE(scene.draft.SetSample(0, value));
    CHECK(scene.draft.Samples()[0].singleFrameTime == 1.0f);
    // 켜면서 준 새 시간이 밖이면 거절한다.
    value.useSingleFrame = false;
    REQUIRE(scene.draft.SetSample(0, value));
    value.useSingleFrame = true;
    value.singleFrameTime = 6.0f;
    CHECK(scene.draft.SetSample(0, value).Error() == ErrorCode::InvalidArgument);
    value.useSingleFrame = false;
    value.singleFrameTime = NaN();
    CHECK(scene.draft.SetSample(0, value).Error() == ErrorCode::InvalidArgument);

    // 처음부터 유한하지 않던 시간은 처음으로 자른다.
    scene.samples[0].singleFrameTime = NaN();
    REQUIRE(scene.Read());
    value = scene.draft.Samples()[0];
    value.useSingleFrame = true;
    REQUIRE(scene.draft.SetSample(0, value));
    CHECK(scene.draft.Samples()[0].singleFrameTime == 0.0f);

    // 프레임이 하나뿐인 클립도 쓴다.
    REQUIRE(scene.draft.ReplaceClip(0, MakeClip(Fresh, 0.0)));
    REQUIRE(scene.draft.AddSample(MakeSample(300.0f), MakeClip(Fresh, 0.0)));
}

// 옮기지 않는 축은 틀린 값이어도 그대로 두고 넓히지 않는다.
TEST(AnimationBlendDraft_MovesOneAxis) {
    BlendDraftScene scene;
    const Vec2 positions[] = {Vec2(100.0f, 350.0f), Vec2(NaN(), NaN())};
    REQUIRE(scene.ready &&
            scene.Fill(MakeAxis(0.0f, 600.0f, 6), MakeAxis(0.0f, 200.0f, 4), ViewOf(positions)));
    AnimationBlendSampleMove move{0, Vec2(200.0f, NaN()), true, false};
    REQUIRE(scene.draft.MoveSamples(Span<const AnimationBlendSampleMove>(&move, 1)));
    CHECK(scene.At(0) == Vec2(200.0f, 350.0f));
    CHECK(scene.draft.Axes()[1].max == 200.0f && scene.draft.Axes()[1].gridDivisions == 4);

    // 둘 다 유한하지 않은 자리도 하나씩 고친다.
    move = {1, Vec2(50.0f, 0.0f), true, false};
    REQUIRE(scene.draft.MoveSamples(Span<const AnimationBlendSampleMove>(&move, 1)));
    CHECK(scene.At(1).x == 50.0f && !math::IsFinite(scene.At(1).y));
    move = {1, Vec2(0.0f, 60.0f), false, true};
    REQUIRE(scene.draft.MoveSamples(Span<const AnimationBlendSampleMove>(&move, 1)));
    CHECK(scene.At(1) == Vec2(50.0f, 60.0f));

    // 같은 번호를 축마다 따로 줄 수 있다.
    const AnimationBlendSampleMove both[] = {{0, Vec2(300.0f, 0.0f), true, false},
                                             {0, Vec2(0.0f, 100.0f), false, true}};
    REQUIRE(scene.draft.MoveSamples(Span<const AnimationBlendSampleMove>(both, 2)));
    CHECK(scene.At(0) == Vec2(300.0f, 100.0f));
}

// 칸으로 나누어떨어지지 않는 범위에서도 끝 눈금은 축의 끝이고 0인 눈금은 0이다.
TEST(AnimationBlendDraft_SnapsExactEnds) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);

    struct EndCase {
        float min;
        float max;
        uint32 divisions;
        float position;
        float expected;
    };

    const EndCase cases[] = {{-100.0f, 0.0f, 11, -1.0f, 0.0f},
                             {-29.0f, 0.0f, 7, -1.0f, 0.0f},
                             {-100.0f, 100.0f, 22, 1.0f, 0.0f},
                             {0.1f, 0.7f, 49, 0.699f, 0.7f}};
    for (const EndCase& value : cases) {
        const float positions[] = {value.position};
        REQUIRE(scene.FillOne(MakeAxis(value.min, value.max, value.divisions, true),
                              ViewOf(positions)) &&
                scene.draft.Finish());
        CHECK(scene.At(0) == Vec2(value.expected, 0.0f));
    }

    // 넓히거나 간격을 지켜 옮긴 끝도 같다.
    const float inside[] = {-150.0f};
    REQUIRE(scene.FillOne(MakeAxis(-200.0f, -100.0f, 11), ViewOf(inside)));
    REQUIRE(scene.MoveOne(0, Vec2(0.0f, 0.0f)));
    CHECK(scene.draft.Axes()[0].max == 0.0f && scene.draft.Axes()[0].gridDivisions == 22);
    REQUIRE(scene.FillOne(MakeAxis(-100.0f, 100.0f, 22, true), ViewOf(inside)));
    AnimationBlendAxis shorter = scene.draft.Axes()[0];
    shorter.max = 1.0f;
    REQUIRE(scene.draft.SetAxis(0, shorter));
    CHECK(scene.draft.Axes()[0].max == 0.0f && scene.draft.Axes()[0].gridDivisions == 11);
}

// 여럿을 함께 옮기면 겹치는지는 모두 옮긴 뒤로 본다.
TEST(AnimationBlendDraft_MovesTogether) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    const AnimationBlendSampleMove swap[] = {{0, Vec2(200.0f, 7.0f)}, {1, Vec2(0.0f, 0.0f)}};
    REQUIRE(scene.draft.MoveSamples(ViewOf(swap)));
    // 축이 하나면 y는 0이다.
    CHECK(scene.At(0) == Vec2(200.0f, 0.0f) && scene.At(1) == Vec2(0.0f, 0.0f));
    const AnimationBlendSampleMove same[] = {{0, Vec2(100.0f, 0.0f)}, {1, Vec2(100.0f, 0.0f)}};
    CHECK(scene.draft.MoveSamples(ViewOf(same)).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.At(0) == Vec2(200.0f, 0.0f));
    // 같은 번호가 둘이면 뒤의 것을 쓴다. 버린 자리는 축을 넓히지 않는다.
    const AnimationBlendSampleMove twice[] = {{0, Vec2(900.0f, 0.0f)}, {0, Vec2(300.0f, 0.0f)}};
    REQUIRE(scene.draft.MoveSamples(ViewOf(twice)));
    CHECK(scene.At(0) == Vec2(300.0f, 0.0f) && scene.AxisIs(0, 0.0f, 600.0f, 6));
    CHECK(scene.draft.MoveSamples(Span<const AnimationBlendSampleMove>()));
}

// 이미 겹쳐 있는 에셋도 하나씩 고칠 수 있다.
TEST(AnimationBlendDraft_RepairsOverlap) {
    BlendDraftScene scene;
    const float positions[] = {100.0f, 100.0f, 300.0f, 300.0f};
    REQUIRE(scene.ready && scene.FillOne(MakeAxis(0.0f, 600.0f, 6), ViewOf(positions)));
    CHECK(scene.MoveOne(0, Vec2(300.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);
    REQUIRE(scene.MoveOne(0, Vec2(200.0f, 0.0f)));
    REQUIRE(scene.MoveOne(3, Vec2(400.0f, 0.0f)));
    CHECK(scene.MoveOne(0, Vec2(100.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);
}

// 범위를 넘으면 눈금의 간격을 지킨 채 넓힌다.
TEST(AnimationBlendDraft_ExpandsRange) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MoveOne(2, Vec2(610.0f, 0.0f)));
    CHECK(scene.AxisIs(0, 0.0f, 700.0f, 7) && scene.At(2) == Vec2(610.0f, 0.0f));
    // 끝에 닿으면 그만큼만 넓힌다.
    REQUIRE(scene.MoveOne(2, Vec2(900.0f, 0.0f)));
    CHECK(scene.AxisIs(0, 0.0f, 900.0f, 9));
    REQUIRE(scene.draft.AddSample(MakeSample(-150.0f), MakeClip(Fresh)));
    CHECK(scene.AxisIs(0, -200.0f, 900.0f, 11));
    // 되돌아와도 줄이지 않는다.
    REQUIRE(scene.MoveOne(2, Vec2(600.0f, 0.0f)));
    CHECK(scene.AxisIs(0, -200.0f, 900.0f, 11));

    const Vec2 positions[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 1.0f)};
    REQUIRE(scene.Fill(MakeAxis(0.0f, 4.0f, 4), MakeAxis(-10.0f, 10.0f, 2), ViewOf(positions)));
    const AnimationBlendSampleMove both[] = {{0, Vec2(-0.5f, 25.0f)}, {1, Vec2(4.5f, -11.0f)}};
    REQUIRE(scene.draft.MoveSamples(ViewOf(both)));
    CHECK(scene.AxisIs(0, -1.0f, 5.0f, 6) && scene.AxisIs(1, -20.0f, 30.0f, 5));
}

// 넓히기의 상한: 보통 1,000칸, 격자 보간을 쓰면 64칸이다.
TEST(AnimationBlendDraft_LimitsExpansion) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.MoveOne(2, Vec2(100001.0f, 0.0f)).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.MoveOne(2, Vec2(-1.0e30f, 0.0f)).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.AxisIs(0, 0.0f, 600.0f, 6));
    REQUIRE(scene.MoveOne(2, Vec2(100000.0f, 0.0f)));
    CHECK(scene.AxisIs(0, 0.0f, 100000.0f, 1000));

    scene.useGrid = true;
    REQUIRE(scene.Read());
    CHECK(scene.MoveOne(2, Vec2(6401.0f, 0.0f)).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(scene.MoveOne(2, Vec2(6400.0f, 0.0f)));
    CHECK(scene.AxisIs(0, 0.0f, 6400.0f, 64));

    // 폭이 float를 넘을 만큼 넓은 축은 넓히지 않는다.
    const float positions[] = {0.0f};
    scene.useGrid = false;
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 3.0e38f, 1), ViewOf(positions)));
    CHECK(scene.MoveOne(0, Vec2(-1.0e38f, 0.0f)).Error() == ErrorCode::CapacityExceeded);
}

// 감싸는 축은 넓히지 않고 같은 입력으로 바꾼다. 두 끝에는 따로 둘 수 있다.
TEST(AnimationBlendDraft_WrapsInput) {
    BlendDraftScene scene;
    const float positions[] = {0.0f, 180.0f};
    REQUIRE(scene.ready &&
            scene.FillOne(MakeAxis(-180.0f, 180.0f, 4, false, true), ViewOf(positions)));
    REQUIRE(scene.MoveOne(0, Vec2(200.0f, 0.0f)));
    CHECK(scene.At(0) == Vec2(-160.0f, 0.0f));
    REQUIRE(scene.MoveOne(0, Vec2(-560.0f, 0.0f)));
    CHECK(scene.At(0) == Vec2(160.0f, 0.0f));
    REQUIRE(scene.MoveOne(0, Vec2(-180.0f, 0.0f)));
    CHECK(scene.At(0) == Vec2(-180.0f, 0.0f) && scene.At(1) == Vec2(180.0f, 0.0f));
    // 540도는 −180도이고 거기에 이미 있다.
    CHECK(scene.draft.AddSample(MakeSample(540.0f), MakeClip(Fresh)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.AxisIs(0, -180.0f, 180.0f, 4));
}

// 표본은 256개까지다.
TEST(AnimationBlendDraft_LimitsSamples) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    for (uint32 index = 3; index < AnimationBlendMaxSamples; ++index) {
        REQUIRE(
            scene.draft.AddSample(MakeSample(static_cast<float>(index) + 0.5f), MakeClip(Idle)));
    }

    CHECK(scene.draft.AddSample(MakeSample(500.0f), MakeClip(Idle)).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(scene.draft.Samples().Size() == AnimationBlendMaxSamples && scene.draft.Finish());
}

// 축을 바꿀 때: 붙이는 축은 간격을 지키고, 아니면 준 값을 그대로 쓴다.
TEST(AnimationBlendDraft_SetsAxis) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 610.0f, 6)));
    CHECK(scene.AxisIs(0, 0.0f, 610.0f, 6));

    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 600.0f, 6, true)));
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 640.0f, 6, true)));
    CHECK(scene.AxisIs(0, 0.0f, 600.0f, 6));
    // 가운데는 올린다.
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 650.0f, 6, true)));
    CHECK(scene.AxisIs(0, 0.0f, 700.0f, 7));
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(-120.0f, 700.0f, 7, true)));
    CHECK(scene.AxisIs(0, -100.0f, 700.0f, 8));
    // 한 칸보다 좁게는 줄지 않는다.
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(-100.0f, -90.0f, 8, true)));
    CHECK(scene.AxisIs(0, -100.0f, 0.0f, 1));
    CHECK(scene.draft.SetAxis(0, MakeAxis(-100.0f, 1.0e6f, 1, true)).Error() ==
          ErrorCode::CapacityExceeded);
    // 둘을 함께 바꾸거나 눈금 수를 바꾸면 준 값이다.
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 610.0f, 1, true)));
    CHECK(scene.AxisIs(0, 0.0f, 610.0f, 1));
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 615.0f, 3, true)));
    CHECK(scene.AxisIs(0, 0.0f, 615.0f, 3));

    constexpr ErrorCode Bad = ErrorCode::InvalidArgument;
    CHECK(scene.draft.SetAxis(0, MakeAxis(615.0f, 615.0f, 3, true)).Error() == Bad);
    CHECK(scene.draft.SetAxis(0, MakeAxis(0.0f, -1.0f, 3, true)).Error() == Bad);
    CHECK(scene.draft.SetAxis(0, MakeAxis(0.0f, NaN(), 3, true)).Error() == Bad);
    CHECK(scene.draft.SetAxis(0, MakeAxis(-3.0e38f, 3.0e38f, 3, true)).Error() == Bad);
    CHECK(scene.draft.SetAxis(0, MakeAxis(0.0f, 615.0f, 0, true)).Error() == Bad);
    CHECK(scene.draft.SetAxis(0, MakeAxis(0.0f, 615.0f, 1001, true)).Error() ==
          ErrorCode::CapacityExceeded);
    AnimationBlendAxis value = scene.draft.Axes()[0];
    value.smoothingTime = -1.0f;
    CHECK(scene.draft.SetAxis(0, value).Error() == Bad);
    value.smoothingTime = 0.5f;
    value.dampingRatio = NaN();
    CHECK(scene.draft.SetAxis(0, value).Error() == Bad);
    value.dampingRatio = 0.5f;
    value.smoothing = static_cast<AnimationBlendSmoothing>(AnimationBlendSmoothingCount);
    CHECK(scene.draft.SetAxis(0, value).Error() == Bad);
    value.smoothing = AnimationBlendSmoothing::Linear;
    CHECK(scene.draft.SetAxis(0, value) && scene.draft.Axes()[0].smoothingTime == 0.5f);
    // 표본은 옮기지 않는다.
    CHECK(scene.At(2) == Vec2(600.0f, 0.0f));
}

// 문제가 있는 축도 읽고 한 칸씩 고칠 수 있다. 그동안은 놓을 수 없다.
TEST(AnimationBlendDraft_RepairsAxis) {
    BlendDraftScene scene;
    const float positions[] = {10.0f};
    REQUIRE(scene.ready && scene.FillOne(MakeAxis(NaN(), NaN(), 0, true), ViewOf(positions)));
    CHECK(scene.MoveOne(0, Vec2(20.0f, 0.0f)).Error() == ErrorCode::NotReady);
    REQUIRE(scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(10.0f, 0.0f));
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, NaN(), 0, true)));
    CHECK(scene.MoveOne(0, Vec2(20.0f, 0.0f)).Error() == ErrorCode::NotReady);
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 100.0f, 0, true)));
    // 0칸이면 범위 안에는 놓지만 넓히거나 붙이지 못한다.
    REQUIRE(scene.MoveOne(0, Vec2(26.0f, 0.0f)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(26.0f, 0.0f));
    CHECK(scene.MoveOne(0, Vec2(101.0f, 0.0f)).Error() == ErrorCode::NotReady);
    REQUIRE(scene.draft.SetAxis(0, MakeAxis(0.0f, 100.0f, 2, true)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(50.0f, 0.0f));

    // 뒤집힌 범위와 상한을 넘은 눈금 수도 고칠 수 있다.
    REQUIRE(scene.FillOne(MakeAxis(100.0f, 0.0f, 2000), ViewOf(positions)));
    AnimationBlendAxis value = scene.draft.Axes()[0];
    value.smoothingTime = 1.0f;
    CHECK(scene.draft.SetAxis(0, value));
    value.max = 200.0f;
    CHECK(scene.draft.SetAxis(0, value));

    // 축이 없거나 셋이면 놓을 수 없다.
    scene.axes.Clear();
    REQUIRE(scene.Read() && scene.draft.Finish());
    CHECK(scene.MoveOne(0, Vec2(1.0f, 0.0f)).Error() == ErrorCode::NotReady);
    for (uint32 count = 0; count < 3; ++count) {
        REQUIRE(scene.axes.TryPushBack(MakeAxis(0.0f, 100.0f, 4, true)));
    }

    REQUIRE(scene.Read() && scene.draft.Finish());
    CHECK(scene.MoveOne(0, Vec2(1.0f, 0.0f)).Error() == ErrorCode::NotReady);
}

// 한 축만 붙일 때: 가장 가까운 눈금으로 옮기고, 겹치면 옮기지 않는다.
TEST(AnimationBlendDraft_SnapsOneAxis) {
    BlendDraftScene scene;
    const float positions[] = {40.0f, 160.0f, 110.0f, 550.0f, 700.0f};
    REQUIRE(scene.ready && scene.FillOne(MakeAxis(0.0f, 600.0f, 6, true), ViewOf(positions)));
    REQUIRE(scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(0.0f, 0.0f) && scene.At(1) == Vec2(200.0f, 0.0f) &&
          scene.At(2) == Vec2(100.0f, 0.0f));
    // 가운데면 앞의 눈금이다. 범위 밖의 것은 그대로다.
    CHECK(scene.At(3) == Vec2(500.0f, 0.0f) && scene.At(4) == Vec2(700.0f, 0.0f));

    // 가장 가까운 눈금에 이미 다른 것이 있으면 그대로 둔다.
    const float blocked[] = {90.0f, 100.0f};
    REQUIRE(scene.FillOne(MakeAxis(0.0f, 600.0f, 6, true), ViewOf(blocked)));
    REQUIRE(scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(90.0f, 0.0f) && scene.At(1) == Vec2(100.0f, 0.0f));

    // 축이 둘이고 x만 붙이면 y가 다른 표본은 같은 눈금에 설 수 있다.
    const Vec2 both[] = {Vec2(0.9f, 1.0f), Vec2(1.2f, 2.0f), Vec2(1.1f, 1.0f)};
    REQUIRE(scene.Fill(MakeAxis(0.0f, 4.0f, 4, true), MakeAxis(0.0f, 4.0f, 4), ViewOf(both)));
    REQUIRE(scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(1.0f, 1.0f) && scene.At(1) == Vec2(1.0f, 2.0f) &&
          scene.At(2) == Vec2(1.1f, 1.0f));

    // y만 붙이는 축도 같다. 눈금에서 아주 조금 벗어난 것도 그 자리를 차지한 것으로 본다.
    const Vec2 waits[] = {Vec2(1.0f, 0.8f), Vec2(1.0f, 1.00005f), Vec2(2.0f, 2.4f)};
    REQUIRE(scene.Fill(MakeAxis(0.0f, 4.0f, 4), MakeAxis(0.0f, 4.0f, 4, true), ViewOf(waits)));
    REQUIRE(scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(1.0f, 0.8f) && scene.At(1) == Vec2(1.0f, 1.0f) &&
          scene.At(2) == Vec2(2.0f, 2.0f));
}

// 두 축을 모두 붙일 때: 서로 가장 가까운 짝만 붙고, 바뀌는 것이 없을 때까지 되풀이한다.
TEST(AnimationBlendDraft_SnapsBothAxes) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    const AnimationBlendAxis x = MakeAxis(0.0f, 4.0f, 4, true);
    const AnimationBlendAxis y = MakeAxis(0.0f, 400.0f, 4, true);
    // 처음에는 (1, 0)에 첫째가 더 가까워 둘째가 기다린다. 첫째가 (0, 0)으로 가면 붙는다. 번호의
    // 순서는 결과를 바꾸지 않는다.
    const Vec2 chain[] = {Vec2(0.49f, 0.0f), Vec2(1.4f, 40.0f)};
    REQUIRE(scene.Fill(x, y, ViewOf(chain)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(0.0f, 0.0f) && scene.At(1) == Vec2(1.0f, 0.0f));
    const Vec2 reversed[] = {Vec2(1.4f, 40.0f), Vec2(0.49f, 0.0f)};
    REQUIRE(scene.Fill(x, y, ViewOf(reversed)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(1.0f, 0.0f) && scene.At(1) == Vec2(0.0f, 0.0f));

    // 한 점에 셋이 모이면 가장 가까운 하나만 붙는다. 거리는 칸으로 잰다: 둘째는 x로 0.3칸, 셋째는
    // y로 0.2칸이다.
    const Vec2 crowd[] = {Vec2(2.4f, 200.0f), Vec2(1.7f, 200.0f), Vec2(2.0f, 220.0f)};
    REQUIRE(scene.Fill(x, y, ViewOf(crowd)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(2.4f, 200.0f) && scene.At(1) == Vec2(1.7f, 200.0f) &&
          scene.At(2) == Vec2(2.0f, 200.0f));

    // 범위 밖의 것은 붙지 않고 안의 것을 막지도 않는다.
    const Vec2 outside[] = {Vec2(4.1f, 0.0f), Vec2(3.7f, 0.0f)};
    REQUIRE(scene.Fill(x, y, ViewOf(outside)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(4.1f, 0.0f) && scene.At(1) == Vec2(4.0f, 0.0f));

    // 거리가 같으면 앞 번호다.
    const Vec2 tie[] = {Vec2(1.25f, 100.0f), Vec2(0.75f, 100.0f)};
    REQUIRE(scene.Fill(x, y, ViewOf(tie)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(1.0f, 100.0f) && scene.At(1) == Vec2(0.75f, 100.0f));

    // 한 축의 범위가 틀렸으면 아무것도 붙이지 않는다.
    REQUIRE(scene.Fill(x, MakeAxis(1.0f, 0.0f, 4, true), ViewOf(tie)) && scene.draft.Finish());
    CHECK(scene.At(0) == Vec2(1.25f, 100.0f));
}

// 할당에 실패하면 초안은 그대로다.
TEST(AnimationBlendDraft_AllocationFailures) {
    BlendDraftScene scene;
    REQUIRE(scene.ready);
    scene.axes[0].snapToGrid = true;
    scene.samples[1].position.x = 210.0f;
    const AnimationBlendSampleMove moves[] = {{0, Vec2(-50.0f, 0.0f)}};
    const auto edit = [&](AnimationBlendDraft& draft, uint32 step) noexcept {
        switch (step) {
        case 0:
            return draft.AddSample(MakeSample(900.0f), MakeClip(Fresh)).Error();
        case 1:
            return draft.MoveSamples(ViewOf(moves)).Error();
        case 2:
            return draft.ReplaceClip(1, MakeClip(Fresh)).Error();
        case 3:
            return scene.ReadInto(draft).Error();
        default:
            return draft.Finish().Error();
        }
    };

    constexpr uint32 Steps = 5;
    constexpr uint64 MaxAttempts = 32;
    for (uint32 step = 0; step < Steps; ++step) {
        test::NFailAllocator failing(scene.allocator);
        bool finished = false;
        for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
            AnimationBlendDraft draft(failing);
            REQUIRE(scene.ReadInto(draft));
            failing.FailOnAttempt(attempt);
            const ErrorCode error = edit(draft, step);
            finished = error == ErrorCode::None;
            failing.DisableFailure();
            CHECK(finished || error == ErrorCode::OutOfMemory);
            CHECK(!finished || attempt > 1);
            if (!finished) {
                CHECK(draft.Samples().Size() == 3 && draft.Clips().Size() == 3 &&
                      draft.Axes()[0].min == 0.0f && draft.Axes()[0].max == 600.0f &&
                      draft.Samples()[0].position.x == 0.0f &&
                      draft.Samples()[1].position.x == 210.0f && ClipOf(draft, 1) == Walk);
            }
        }

        CHECK(finished);
    }
}

// 무작위로 고쳐도 범위 밖에 남은 표본 말고는 규칙을 어기지 않고, 두 번 마무리해도 같다.
TEST(AnimationBlendDraft_RandomEdits) {
    constexpr uint32 Rounds = 1000;
    constexpr uint64 Seed = 0xB1E4D;
    BlendDraftScene scene;
    const Vec2 start[] = {Vec2(0.0f, 0.0f), Vec2(3.0f, 3.0f)};
    REQUIRE(scene.ready &&
            scene.Fill(MakeAxis(0.0f, 8.0f, 8, true), MakeAxis(-4.0f, 4.0f, 4), ViewOf(start)));
    AnimationBlendDraft& draft = scene.draft;
    RandomStream random(Seed);
    uint32 accepted = 0;
    for (uint32 round = 0; round < Rounds; ++round) {
        const uint32 count = static_cast<uint32>(draft.Samples().Size());
        const uint32 picked = count == 0 ? 0 : random.NextUInt32Below(count);
        const Vec2 position(static_cast<float>(random.NextDouble01() * 16.0 - 4.0),
                            static_cast<float>(random.NextDouble01() * 16.0 - 8.0));
        const AnimationBlendDraftClip clip = MakeClip(Idle + random.NextUInt32Below(4));
        ErrorCode error = ErrorCode::None;
        switch (random.NextUInt32Below(6)) {
        case 0:
        case 1:
            error = draft.AddSample(MakeSample(position.x, position.y), clip).Error();
            break;
        case 2:
            error = count == 0 ? error : scene.MoveOne(picked, position).Error();
            break;
        case 3:
            error = count == 0 ? error : draft.ReplaceClip(picked, clip).Error();
            break;
        case 4: {
            const uint32 removed[] = {picked};
            error = count < 24 ? error : draft.RemoveSamples(ViewOf(removed)).Error();
            break;
        }
        default: {
            const uint32 axis = random.NextUInt32Below(2);
            AnimationBlendAxis value = draft.Axes()[axis];
            if (random.NextBool()) {
                value.max = value.min + static_cast<float>(1 + random.NextUInt32Below(48)) / 7.0f;
            } else {
                value.gridDivisions = 1 + random.NextUInt32Below(12);
            }

            value.snapToGrid = random.NextBool();
            value.wrapInput = random.NextUInt32Below(4) == 0;
            error = draft.SetAxis(axis, value).Error();
            break;
        }
        }

        // 드물게 같은 자리나 상한에 걸린다.
        CHECK(error == ErrorCode::None || error == ErrorCode::AlreadyExists ||
              error == ErrorCode::CapacityExceeded);
        accepted += error == ErrorCode::None ? 1 : 0;
        const auto isInside = [&](uint32 index) noexcept {
            const Vec2 at = draft.Samples()[index].position;
            const Span<const AnimationBlendAxis> ends = draft.Axes();
            return at.x >= ends[0].min && at.x <= ends[0].max && at.y >= ends[1].min &&
                   at.y <= ends[1].max;
        };
        Array<bool> wasInside(scene.allocator);
        for (uint32 index = 0; index < draft.Samples().Size(); ++index) {
            REQUIRE(wasInside.TryPushBack(isInside(index)));
        }

        REQUIRE(draft.Finish());
        // 붙이기는 표본을 범위 밖으로 밀어내지 않고, 밖의 것을 끌어오지도 않는다.
        for (uint32 index = 0; index < wasInside.Size(); ++index) {
            CHECK(isInside(index) == wasInside[index]);
        }

        const Span<const AnimationBlendAxis> axes = draft.Axes();
        CHECK(HasUsableAnimationBlendRange(axes[0]) && HasUsableAnimationBlendRange(axes[1]) &&
              axes[0].gridDivisions > 0 && axes[1].gridDivisions > 0);
        const Span<const AnimationBlendSample> samples = draft.Samples();
        Array<Vec2> positions(scene.allocator);
        for (uint32 right = 0; right < samples.Size(); ++right) {
            CHECK(samples[right].clip < draft.Clips().Size());
            REQUIRE(positions.TryPushBack(samples[right].position));
            for (uint32 left = 0; left < right; ++left) {
                CHECK(!IsSameAnimationBlendPosition(axes, samples[left].position,
                                                    samples[right].position));
            }
        }

        for (uint32 index = 0; index < draft.Clips().Size(); ++index) {
            bool isUsed = false;
            for (const AnimationBlendSample& sample : samples) {
                isUsed = isUsed || sample.clip == index;
            }

            CHECK(isUsed);
        }

        REQUIRE(draft.Finish());
        for (uint32 index = 0; index < positions.Size(); ++index) {
            CHECK(draft.Samples()[index].position == positions[index]);
        }
    }

    CHECK(accepted > Rounds * 9 / 10);
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_blend_draft_tests_file
