#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR4c 시험이다(Docs/Design/AnimationRuntime 7.7.5절): 커브 묶음·연산·클립·additive 커브.
namespace rocks::test {
namespace curve_blend_tests_file {

constexpr float Tolerance = 1.0e-5f;
// 할당 실패 시험이 쓰는 이름 수다(첫 끼우기가 잡는 용량보다 많아야 한다).
constexpr uint32 ManyCurveCount = 64;

// 묶음에 넣을 (이름 번호, 값) 쌍이다.
struct Entry {
    uint32 id = 0;
    float value = 0.0f;
};

struct CurveFixture {
    CurveFixture() noexcept : names(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        for (const char* text : {"a", "b", "c", "d"}) {
            auto name = names.TryIntern(text);
            ready = ready && name.IsOk();
            if (name) {
                ids[count++] = name.Value();
            }
        }
    }

    // name·value 쌍으로 묶음을 채운다(이름 번호는 ids 번호).
    bool Fill(CurveSet& curves, std::initializer_list<Entry> entries) noexcept {
        curves.Clear();
        for (const Entry& entry : entries) {
            if (!curves.TrySet(ids[entry.id], entry.value)) {
                return false;
            }
        }

        return true;
    }

    // curves가 정확히 이 쌍들인지(이름 순 정렬 포함)다.
    bool Matches(const CurveSet& curves, std::initializer_list<Entry> entries) const noexcept {
        if (curves.Size() != entries.size()) {
            return false;
        }

        for (const Entry& entry : entries) {
            if (!curves.Contains(ids[entry.id]) ||
                !Near(curves.Get(ids[entry.id]), entry.value, Tolerance)) {
                return false;
            }
        }

        const Span<const CurveValue> values = curves.Values();
        for (usize index = 1; index < values.Size(); ++index) {
            if (values[index - 1].name == values[index].name) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    Name ids[4];
    uint32 count = 0;
    bool ready = false;
};

// 끼우기·바꾸기·지우기·찾기, 어떤 순서로 넣어도 이름 순으로 정렬된다.
TEST(CurveSet_Basics) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet curves(fixture.allocator);
    REQUIRE(fixture.Fill(curves, {{3, 4.0f}, {0, 1.0f}, {2, 3.0f}, {1, 2.0f}}));
    CHECK(fixture.Matches(curves, {{0, 1.0f}, {1, 2.0f}, {2, 3.0f}, {3, 4.0f}}));
    REQUIRE(curves.TrySet(fixture.ids[2], 7.0f));
    CHECK(curves.Size() == 4 && Near(curves.Get(fixture.ids[2]), 7.0f, Tolerance));
    curves.Remove(fixture.ids[1]);
    curves.Remove(fixture.ids[1]);
    CHECK(!curves.Contains(fixture.ids[1]) && curves.Size() == 3);
    CHECK(Near(curves.Get(fixture.ids[1], -1.0f), -1.0f, Tolerance));
    // 다른 순서로 넣은 묶음과 같은 순서다.
    CurveSet other(fixture.allocator);
    REQUIRE(fixture.Fill(other, {{2, 0.0f}, {3, 0.0f}, {0, 0.0f}}));
    for (usize index = 0; index < curves.Size(); ++index) {
        CHECK(curves.Values()[index].name == other.Values()[index].name);
    }

    // None 이름도 하나의 이름이다.
    REQUIRE(curves.TrySet(Name{}, 9.0f));
    CHECK(Near(curves.Get(Name{}), 9.0f, Tolerance));
    curves.Clear();
    CHECK(curves.Size() == 0);
}

// 할당 실패면 묶음은 그대로다(끼우기·합집합).
TEST(CurveSet_AllocationFailure) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    NFailAllocator failing(fixture.allocator);
    CurveSet curves(failing);
    REQUIRE(fixture.Fill(curves, {{0, 1.0f}}));
    CurveSet other(fixture.allocator);
    for (uint32 index = 0; index < ManyCurveCount; ++index) {
        const char text[] = {'n', static_cast<char>('0' + index / 10),
                             static_cast<char>('0' + index % 10), '\0'};
        auto name = fixture.names.TryIntern(StringView(text, 3));
        REQUIRE(name);
        REQUIRE(other.TrySet(name.Value(), 1.0f));
    }

    failing.FailOnAttempt(1);
    CHECK(!AccumulateCurves(curves, other, 1.0f));
    CHECK(fixture.Matches(curves, {{0, 1.0f}}));
    failing.DisableFailure();
    REQUIRE(AccumulateCurves(curves, other, 1.0f));
    CHECK(curves.Size() == ManyCurveCount + 1 && Near(curves.Get(fixture.ids[0]), 1.0f, Tolerance));

    // TrySet: 용량을 늘려야 하는 첫 끼우기가 실패하면 그 이름은 없고 크기도 그대로다.
    CurveSet grown(failing);
    failing.FailOnAttempt(2);
    bool failedOnce = false;
    for (const CurveValue& entry : other.Values()) {
        const uint32 before = grown.Size();
        if (!grown.TrySet(entry.name, entry.value)) {
            CHECK(grown.Size() == before && !grown.Contains(entry.name));
            failedOnce = true;
            break;
        }
    }

    CHECK(failedOnce);

    // Lerp(UnionInto)·Override: out은 그대로다.
    failing.DisableFailure();
    CurveSet small(fixture.allocator);
    CurveSet lerped(failing);
    REQUIRE(fixture.Fill(small, {{1, 2.0f}}));
    REQUIRE(fixture.Fill(lerped, {{0, 5.0f}}));
    failing.FailOnAttempt(1);
    CHECK(!LerpCurves(lerped, small, other, 0.5f));
    CHECK(fixture.Matches(lerped, {{0, 5.0f}}));
    failing.FailOnAttempt(1);
    CHECK(!OverrideCurves(lerped, other));
    CHECK(fixture.Matches(lerped, {{0, 5.0f}}));

    // 클립 채우기: out은 그대로다.
    ClipPlayback playback(fixture.allocator);
    for (const CurveValue& entry : other.Values()) {
        ClipCurve curve(fixture.allocator);
        curve.name = entry.name;
        REQUIRE(curve.curve.TryAddKey(0.0f, entry.value));
        REQUIRE(playback.curves.TryPushBack(Move(curve)));
    }

    failing.FailOnAttempt(1);
    CHECK(!EvaluateClipCurveSet(playback, 0.0, lerped));
    CHECK(fixture.Matches(lerped, {{0, 5.0f}}));
    failing.DisableFailure();
    REQUIRE(EvaluateClipCurveSet(playback, 0.0, lerped));
    CHECK(lerped.Size() == ManyCurveCount);
}

// None 계열은 번호로만 같고(번호 없는 NoneDisplay = None) 번호 순, 그 뒤 일반 이름, 구조가 틀린
// 이름은 맨 뒤다.
TEST(CurveSet_NoneFamilyOrder) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    constexpr uint64 DisplayDomain = 1;
    constexpr uint64 DisplayId = 7;
    constexpr uint64 BrokenId = 5;
    const Name noneDisplay{
        .domain = DisplayDomain, .displayId = DisplayId, .kind = NameKind::NoneDisplay};
    const Name noneDisplayOne{.domain = DisplayDomain,
                              .displayId = DisplayId,
                              .number = 1,
                              .kind = NameKind::NoneDisplay};
    const Name noneDisplayTwo{.domain = DisplayDomain,
                              .displayId = DisplayId,
                              .number = 2,
                              .kind = NameKind::NoneDisplay};
    const Name broken{.id = BrokenId, .displayId = BrokenId, .kind = NameKind::Normal};
    REQUIRE(noneDisplay == Name{} && !broken.IsValid());

    CurveSet curves(fixture.allocator);
    REQUIRE(curves.TrySet(broken, 5.0f));
    REQUIRE(curves.TrySet(fixture.ids[0], 4.0f));
    REQUIRE(curves.TrySet(noneDisplayTwo, 3.0f));
    REQUIRE(curves.TrySet(Name{}, 1.0f));
    REQUIRE(curves.TrySet(noneDisplayOne, 2.0f));
    // 번호 없는 NoneDisplay는 None과 같은 이름이라 값만 바뀐다.
    REQUIRE(curves.TrySet(noneDisplay, 0.5f));
    REQUIRE(curves.Size() == 5);
    const Name expected[] = {Name{}, noneDisplayOne, noneDisplayTwo, fixture.ids[0], broken};
    const float expectedValues[] = {0.5f, 2.0f, 3.0f, 4.0f, 5.0f};
    for (usize index = 0; index < curves.Size(); ++index) {
        CHECK(curves.Values()[index].name == expected[index]);
        CHECK(Near(curves.Values()[index].value, expectedValues[index], Tolerance));
    }

    curves.Remove(noneDisplay);
    CHECK(!curves.Contains(Name{}) && curves.Contains(noneDisplayOne) && curves.Size() == 4);
}

// Override·Accumulate: weight 1 근처는 곱하지 않고, 의미 없는 weight는 누적하지 않는다.
TEST(CurveBlend_OverrideAccumulate) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet source(fixture.allocator);
    CurveSet out(fixture.allocator);
    REQUIRE(fixture.Fill(source, {{0, 2.0f}, {2, 4.0f}}));
    REQUIRE(fixture.Fill(out, {{1, 9.0f}}));
    REQUIRE(OverrideCurves(out, source, 0.5f));
    CHECK(fixture.Matches(out, {{0, 1.0f}, {2, 2.0f}}));
    REQUIRE(OverrideCurves(out, source));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {2, 4.0f}}));

    // 합집합 두 방향: out에만 있는 1, additive에만 있는 3.
    CurveSet additive(fixture.allocator);
    REQUIRE(fixture.Fill(out, {{0, 1.0f}, {1, 1.0f}}));
    REQUIRE(fixture.Fill(additive, {{0, 2.0f}, {3, 4.0f}}));
    REQUIRE(AccumulateCurves(out, additive, 0.5f));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {1, 1.0f}, {3, 2.0f}}));
    REQUIRE(AccumulateCurves(out, additive, 1.0e-5f));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {1, 1.0f}, {3, 2.0f}}));
}

// 한쪽이 빈 묶음인 합집합: 빈 쪽은 모든 이름이 0이다.
TEST(CurveBlend_EmptySide) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet a(fixture.allocator);
    CurveSet empty(fixture.allocator);
    CurveSet out(fixture.allocator);
    REQUIRE(fixture.Fill(a, {{0, 2.0f}, {1, 4.0f}}));
    REQUIRE(LerpCurves(out, a, empty, 0.5f));
    CHECK(fixture.Matches(out, {{0, 1.0f}, {1, 2.0f}}));
    REQUIRE(LerpCurves(out, empty, a, 0.25f));
    CHECK(fixture.Matches(out, {{0, 0.5f}, {1, 1.0f}}));
    REQUIRE(LerpCurves(out, empty, empty, 0.5f));
    CHECK(out.Size() == 0);

    REQUIRE(AccumulateCurves(out, a, 1.0f));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {1, 4.0f}}));
    out.Clear();
    REQUIRE(ConvertCurvesToAdditive(out, a));
    CHECK(fixture.Matches(out, {{0, -2.0f}, {1, -4.0f}}));
    REQUIRE(MaxCurves(a, empty));
    CHECK(fixture.Matches(a, {{0, 2.0f}, {1, 4.0f}}));
    REQUIRE(CombineCurves(empty, a));
    CHECK(fixture.Matches(empty, {{0, 2.0f}, {1, 4.0f}}));
}

// Lerp·LerpTo: 합집합(없는 쪽 0), α 경계는 복사·그대로.
TEST(CurveBlend_Lerp) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet a(fixture.allocator);
    CurveSet b(fixture.allocator);
    CurveSet out(fixture.allocator);
    REQUIRE(fixture.Fill(a, {{0, 2.0f}, {1, 4.0f}}));
    REQUIRE(fixture.Fill(b, {{1, 8.0f}, {2, 10.0f}}));
    REQUIRE(LerpCurves(out, a, b, 0.25f));
    CHECK(fixture.Matches(out, {{0, 1.5f}, {1, 5.0f}, {2, 2.5f}}));
    REQUIRE(LerpCurves(out, a, b, 1.0e-5f));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {1, 4.0f}}));
    // 1 − 1e-5는 float 반올림으로 차이가 1e-5보다 조금 커서 경계 안쪽 값을 쓴다.
    REQUIRE(LerpCurves(out, a, b, 1.0f - 5.0e-6f));
    CHECK(fixture.Matches(out, {{1, 8.0f}, {2, 10.0f}}));

    REQUIRE(LerpCurvesTo(a, b, 0.0f));
    CHECK(fixture.Matches(a, {{0, 2.0f}, {1, 4.0f}}));
    REQUIRE(LerpCurvesTo(a, b, 0.5f));
    CHECK(fixture.Matches(a, {{0, 1.0f}, {1, 6.0f}, {2, 5.0f}}));
    REQUIRE(LerpCurvesTo(a, b, 1.0f));
    CHECK(fixture.Matches(a, {{1, 8.0f}, {2, 10.0f}}));
}

// LerpValid·LerpValidTo: 한쪽만 있으면 그 값을 지킨다.
TEST(CurveBlend_LerpValid) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet a(fixture.allocator);
    CurveSet b(fixture.allocator);
    CurveSet out(fixture.allocator);
    REQUIRE(fixture.Fill(a, {{0, 2.0f}, {1, 4.0f}}));
    REQUIRE(fixture.Fill(b, {{1, 8.0f}, {2, 10.0f}}));
    REQUIRE(LerpValidCurves(out, a, b, 0.25f));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {1, 5.0f}, {2, 10.0f}}));
    REQUIRE(LerpValidCurvesTo(a, b, 0.5f));
    CHECK(fixture.Matches(a, {{0, 2.0f}, {1, 6.0f}, {2, 10.0f}}));
}

// ConvertToAdditive·Max·Min·Combine·CombinePreserved.
TEST(CurveBlend_CombineFamily) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet target(fixture.allocator);
    CurveSet other(fixture.allocator);
    REQUIRE(fixture.Fill(other, {{1, 5.0f}, {2, -3.0f}}));

    REQUIRE(fixture.Fill(target, {{0, 1.0f}, {1, 2.0f}}));
    REQUIRE(ConvertCurvesToAdditive(target, other));
    CHECK(fixture.Matches(target, {{0, 1.0f}, {1, -3.0f}, {2, 3.0f}}));

    REQUIRE(fixture.Fill(target, {{0, 1.0f}, {1, 2.0f}}));
    REQUIRE(MaxCurves(target, other));
    CHECK(fixture.Matches(target, {{0, 1.0f}, {1, 5.0f}, {2, -3.0f}}));

    REQUIRE(fixture.Fill(target, {{0, 1.0f}, {1, 7.0f}}));
    REQUIRE(MinCurves(target, other));
    CHECK(fixture.Matches(target, {{0, 1.0f}, {1, 5.0f}, {2, -3.0f}}));

    REQUIRE(fixture.Fill(target, {{0, 1.0f}, {1, 2.0f}}));
    REQUIRE(CombineCurves(target, other));
    CHECK(fixture.Matches(target, {{0, 1.0f}, {1, 5.0f}, {2, -3.0f}}));

    REQUIRE(fixture.Fill(target, {{0, 1.0f}, {1, 2.0f}}));
    REQUIRE(CombinePreservedCurves(target, other));
    CHECK(fixture.Matches(target, {{0, 1.0f}, {1, 2.0f}, {2, -3.0f}}));
}

// BlendCurves: 셋 가중, 빈 입력은 out 그대로.
TEST(CurveBlend_BlendCurves) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    CurveSet a(fixture.allocator);
    CurveSet b(fixture.allocator);
    CurveSet c(fixture.allocator);
    CurveSet out(fixture.allocator);
    REQUIRE(fixture.Fill(a, {{0, 10.0f}}));
    REQUIRE(fixture.Fill(b, {{0, 20.0f}, {1, 10.0f}}));
    REQUIRE(fixture.Fill(c, {{2, 10.0f}}));
    const CurveSet* sources[] = {&a, &b, &c};
    const float weights[] = {0.2f, 0.3f, 0.5f};
    REQUIRE(BlendCurves(sources, weights, out));
    CHECK(fixture.Matches(out, {{0, 8.0f}, {1, 3.0f}, {2, 5.0f}}));
    REQUIRE(BlendCurves(Span<const CurveSet* const>(), Span<const float>(), out));
    CHECK(fixture.Matches(out, {{0, 8.0f}, {1, 3.0f}, {2, 5.0f}}));
}

// 클립에서 채우기(이름 순 정렬)와 additive 커브(RefPose·Frame·LocalFrame·유효하지 않음).
TEST(CurveBlend_ClipAndAdditive) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    // 대상(1 fps, 키 3개): d = 6(상수), a = 2(상수). 기준(1 fps, 키 2개): a = 0.5(상수), c = 1.
    ClipPlayback target(fixture.allocator);
    target.sampleRate = FrameRate::TryCreate(1, 1).Value();
    target.sampleCount = 3;
    ClipPlayback base(fixture.allocator);
    base.sampleRate = FrameRate::TryCreate(1, 1).Value();
    base.sampleCount = 2;
    auto add = [&](ClipPlayback& playback, uint32 id, float value) noexcept {
        ClipCurve curve(fixture.allocator);
        curve.name = fixture.ids[id];
        return curve.curve.TryAddKey(0.0f, value).IsOk() &&
               playback.curves.TryPushBack(Move(curve)).IsOk();
    };
    REQUIRE(add(target, 3, 6.0f) && add(target, 0, 2.0f));
    REQUIRE(add(base, 0, 0.5f) && add(base, 2, 1.0f));

    CurveSet out(fixture.allocator);
    CurveSet scratch(fixture.allocator);
    REQUIRE(EvaluateClipCurveSet(target, 1.0, out));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {3, 6.0f}}));

    AdditiveClipInput input;
    input.type = AdditiveType::LocalSpace;
    input.basePose = AdditiveBasePose::RefPose;
    REQUIRE(EvaluateAdditiveClipCurves(target, 1.0, input, out, scratch));
    CHECK(fixture.Matches(out, {{0, 2.0f}, {3, 6.0f}}));

    input.basePose = AdditiveBasePose::Frame;
    // 커브 평가는 연결을 읽지 않지만 유효성은 기준 클립(연결·재생)이 있어야 한다.
    ClipBinding unusedBinding(fixture.allocator);
    input.basePlayback = &base;
    input.baseBinding = &unusedBinding;
    REQUIRE(EvaluateAdditiveClipCurves(target, 1.0, input, out, scratch));
    CHECK(fixture.Matches(out, {{0, 1.5f}, {2, -1.0f}, {3, 6.0f}}));

    input.basePose = AdditiveBasePose::LocalFrame;
    REQUIRE(EvaluateAdditiveClipCurves(target, 1.0, input, out, scratch));
    CHECK(fixture.Matches(out, {{0, 0.0f}, {3, 0.0f}}));

    input.basePose = AdditiveBasePose::Scaled;
    input.basePlayback = nullptr;
    REQUIRE(EvaluateAdditiveClipCurves(target, 1.0, input, out, scratch));
    CHECK(out.Size() == 0);
}

// 시간에 따라 바뀌는 커브: 차이는 대상(t) − 기준(기준 시간)이다(Frame·LocalFrame·Scaled).
TEST(CurveBlend_AdditiveTimeVarying) {
    CurveFixture fixture;
    REQUIRE(fixture.ready);
    // 대상(1 fps, 키 5개 — 길이 4초): a는 0초 0 → 4초 8. 기준(1 fps, 키 3개 — 길이 2초): a는 0초 1
    // → 2초 5.
    ClipPlayback target(fixture.allocator);
    target.sampleRate = FrameRate::TryCreate(1, 1).Value();
    target.sampleCount = 5;
    ClipPlayback base(fixture.allocator);
    base.sampleRate = FrameRate::TryCreate(1, 1).Value();
    base.sampleCount = 3;
    auto add = [&](ClipPlayback& playback, float endTime, float startValue,
                   float endValue) noexcept {
        ClipCurve curve(fixture.allocator);
        curve.name = fixture.ids[0];
        return curve.curve.TryAddKey(0.0f, startValue).IsOk() &&
               curve.curve.TryAddKey(endTime, endValue).IsOk() &&
               playback.curves.TryPushBack(Move(curve)).IsOk();
    };
    REQUIRE(add(target, 4.0f, 0.0f, 8.0f) && add(base, 2.0f, 1.0f, 5.0f));
    const auto& targetCurve = target.curves[0].curve;
    const auto& baseCurve = base.curves[0].curve;
    constexpr double TargetSeconds = 3.0;
    constexpr int32 BaseFrame = 1;
    // 프레임 기준 시간은 길이 × frame / 키 수다(7.6.2절, UE GetAdditiveBasePose): 기준 2 × 1/3,
    // 대상 4 × 1/5.
    constexpr float BaseFrameSeconds = 2.0f / 3.0f;
    constexpr float LocalFrameSeconds = 4.0f / 5.0f;
    // Scaled: 3 / 4 지점 → 기준 2초 × 0.75.
    constexpr float ScaledBaseSeconds = 1.5f;
    const float targetValue = targetCurve.Evaluate(static_cast<float>(TargetSeconds));

    ClipBinding unusedBinding(fixture.allocator);
    AdditiveClipInput input;
    input.type = AdditiveType::LocalSpace;
    input.basePlayback = &base;
    input.baseBinding = &unusedBinding;
    input.basePoseFrame = BaseFrame;
    CurveSet out(fixture.allocator);
    CurveSet scratch(fixture.allocator);

    input.basePose = AdditiveBasePose::Frame;
    REQUIRE(EvaluateAdditiveClipCurves(target, TargetSeconds, input, out, scratch));
    const float frameDiff = targetValue - baseCurve.Evaluate(BaseFrameSeconds);
    CHECK(fixture.Matches(out, {{0, frameDiff}}));

    input.basePose = AdditiveBasePose::LocalFrame;
    REQUIRE(EvaluateAdditiveClipCurves(target, TargetSeconds, input, out, scratch));
    const float localDiff = targetValue - targetCurve.Evaluate(LocalFrameSeconds);
    CHECK(fixture.Matches(out, {{0, localDiff}}));

    input.basePose = AdditiveBasePose::Scaled;
    REQUIRE(EvaluateAdditiveClipCurves(target, TargetSeconds, input, out, scratch));
    const float scaledDiff = targetValue - baseCurve.Evaluate(ScaledBaseSeconds);
    CHECK(fixture.Matches(out, {{0, scaledDiff}}));
    // 세 기준 시간이 서로 다른 값을 만들어야 시험이 기준 시간을 구별한다.
    CHECK(!Near(frameDiff, localDiff, Tolerance) && !Near(frameDiff, scaledDiff, Tolerance));
}

} // namespace curve_blend_tests_file
} // namespace rocks::test
