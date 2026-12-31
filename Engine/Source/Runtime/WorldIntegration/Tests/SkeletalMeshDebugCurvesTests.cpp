#include "AnimationPostProcessRig.h"

#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/CurveValue.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집기가 커브를 덮는다(Docs/Design/AnimationGraph 27.6절).
namespace rocks::test {
namespace skeletal_mesh_debug_curves_tests_file {

using namespace graph_component_fixture;

constexpr float Forced = 0.25f;
constexpr float PlayedMorph = 0.5f;

struct CurveRig : PostRig {
    explicit CurveRig(WorldKind kind = WorldKind::Preview) noexcept : PostRig(kind) {
    }

    ErrorCode OverrideError(Span<const CurveValue> values) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugOverrideCurves(values));
            return true;
        });
        return error;
    }

    bool Override(StringView name, float value) noexcept {
        const CurveValue values[] = {{N(name), value}};
        return OverrideError(values) == ErrorCode::None;
    }

    bool Clear() noexcept {
        return OverrideError({}) == ErrorCode::None;
    }

    bool Advance(double seconds = ShortFrame) noexcept {
        return With(
            [&](SkeletalMeshComponent& c) noexcept { return c.AdvanceInEditor(seconds).IsOk(); });
    }

    // 화면에 보이는 커브다. 없으면 비어 있다.
    Optional<float> Shown(StringView name) noexcept {
        Optional<float> value;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            if (view.curves != nullptr && view.curves->Contains(N(name))) {
                value = view.curves->Get(N(name));
            }

            return true;
        });
        return value;
    }

    // 덮기 전의 커브다. 없으면 비어 있다.
    Optional<float> Animated(StringView name) noexcept {
        Optional<float> value;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            for (const CurveValue& curve : c.DebugAnimatedCurves()) {
                if (curve.name == N(name)) {
                    value = curve.value;
                }
            }

            return true;
        });
        return value;
    }
};

// 클립의 커브를 덮으면 morph와 PoseView에 닿고, 풀면 다음 진행에 돌아온다.
TEST(SkeletalMeshDebugCurves_OverridesAnimatedCurves) {
    CurveRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Advance() && rig.IsMorph(ClipMorph));
    REQUIRE(rig.Override("m0", Forced));
    // 진행하기 전에는 앞의 값이다.
    CHECK(rig.Shown("m0") == Optional<float>(ClipMorph));
    REQUIRE(rig.Advance(0.0));
    CHECK(rig.IsMorph(Forced) && rig.Shown("m0") == Optional<float>(Forced));
    CHECK(rig.Animated("m0") == Optional<float>(ClipMorph));
    // 정한 값 전부를 바꾼다.
    REQUIRE(rig.Override("other", 2.0f) && rig.Advance());
    CHECK(rig.IsMorph(ClipMorph) && rig.Shown("other") == Optional<float>(2.0f));
    CHECK(!rig.Animated("other"));
    REQUIRE(rig.Clear() && rig.Advance(0.0));
    CHECK(rig.IsMorph(ClipMorph) && !rig.Shown("other"));
}

// 재생하는 것이 없거나 커브 평가를 꺼도 덮는다. 메시를 다시 넣어도 남는다.
TEST(SkeletalMeshDebugCurves_WithoutAnimatedCurves) {
    CurveRig rig;
    REQUIRE(rig.ready && rig.Override("m0", Forced) && rig.Advance());
    CHECK(rig.IsReference() && rig.IsMorph(Forced) && !rig.Animated("m0"));
    REQUIRE(rig.ApplyMesh(HeroAsset) && rig.Advance());
    CHECK(rig.IsMorph(Forced));

    REQUIRE(rig.HoldClip() && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAllowAnimCurveEvaluation(false);
        return true;
    }) && rig.Advance());
    CHECK(rig.IsMorph(Forced) && !rig.Animated("m0"));
    REQUIRE(rig.Clear() && rig.Advance());
    CHECK(rig.IsMorph(0.0f));
}

// 컴포지션과 후처리가 낸 커브보다 뒤에 덮는다.
TEST(SkeletalMeshDebugCurves_AfterCompositionsAndPostProcess) {
    CurveRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.UsePost() &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 1.0f, 2.0f, PlayedMorph)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Advance(0.5) && rig.IsPostPlaying());
    CHECK(rig.IsMorph(PlayedMorph));
    REQUIRE(rig.Override("m0", Forced) && rig.Advance());
    CHECK(rig.IsMorph(Forced) && rig.Animated("m0") == Optional<float>(PlayedMorph));
}

// 관성 블렌드는 덮은 값에서 시작하지 않는다. 블렌드하는 동안 풀면 그때의 재생 값이다.
TEST(SkeletalMeshDebugCurves_DoNotSeedInertialBlends) {
    CurveRig rig;
    CurveRig plain;
    for (CurveRig* const each : {&rig, &plain}) {
        const MutableComposition data = each->Pose("Body", "DefaultSlot", 1.0f, 2.0f, PlayedMorph);
        REQUIRE(each->ready && data);
        data->blendIn.mode = CompositionBlendMode::Inertial;
        REQUIRE(each->HoldClip() && each->Apply(Attack, data) && each->Advance());
        REQUIRE(each == &plain || (each->Override("m0", 4.0f) && each->Advance(0.0)));
        REQUIRE(!each->Play(Attack).IsNull() && each->Advance(HalfBlend));
    }

    CHECK(rig.Shown("m0") == Optional<float>(4.0f));
    const Optional<float> expected = plain.Animated("m0");
    REQUIRE(expected && rig.Animated("m0"));
    CHECK(Near(*rig.Animated("m0"), *expected, PoseTolerance));
    REQUIRE(rig.Clear() && rig.Advance(0.0) && plain.Advance(0.0));
    CHECK(Near(*rig.Shown("m0"), *plain.Shown("m0"), PoseTolerance));
}

// 할당에 실패한 프레임 뒤에도 덮은 값이 남고, 다음 진행에 다시 덮는다.
TEST(SkeletalMeshDebugCurves_FailedFrame) {
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    bool isFinished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !isFinished; ++attempt) {
        CurveRig rig;
        REQUIRE(rig.ready && rig.HoldClip() && rig.Override("m0", Forced));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        (void)rig.Advance();
        isFinished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        failures += isFinished ? 0 : 1;
        REQUIRE(rig.Advance());
        CHECK(rig.IsMorph(Forced) && rig.Shown("m0") == Optional<float>(Forced));
        CHECK(rig.Animated("m0") == Optional<float>(ClipMorph));
    }

    CHECK(isFinished && failures > 0);
}

// 실패한 프레임에는 앞에서 보이던 커브가 남는다. 덮기 전의 커브는 덮은 값이 되지 않는다.
TEST(SkeletalMeshDebugCurves_FailedFrameKeepsCurves) {
    constexpr uint64 MaxAttempts = 64;
    // 덮은 값이 많아 보일 커브의 자리를 새로 잡아야 한다.
    constexpr StringView Letters = "abcdefghijklmnopqrstuvwxyz";
    uint64 failures = 0;
    bool isFinished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !isFinished; ++attempt) {
        CurveRig rig;
        REQUIRE(rig.ready && rig.HoldClip() && rig.Advance() && rig.IsMorph(ClipMorph));
        Array<CurveValue> values(rig.fixture.allocator);
        REQUIRE(values.TryPushBack({rig.N("m0"), Forced}));
        for (usize index = 0; index < Letters.ByteCount(); ++index) {
            REQUIRE(values.TryPushBack({rig.N(Letters.SliceBytes(index, 1)), 1.0f}));
        }

        const Array<CurveValue>& list = values;
        REQUIRE(rig.OverrideError(list.View()) == ErrorCode::None);
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        (void)rig.Advance();
        isFinished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        failures += isFinished ? 0 : 1;
        const Optional<float> shown = rig.Shown("m0");
        CHECK(shown == Optional<float>(ClipMorph) || shown == Optional<float>(Forced));
        CHECK(rig.IsMorph(ClipMorph) || rig.IsMorph(Forced));
        CHECK(rig.Animated("m0") == Optional<float>(ClipMorph) && !rig.Animated("a"));
        REQUIRE(rig.Advance());
        CHECK(rig.IsMorph(Forced) && rig.Shown("a") == Optional<float>(1.0f));
    }

    CHECK(isFinished && failures > 0);
}

// 받을 수 없으면 앞의 것이 그대로다.
TEST(SkeletalMeshDebugCurves_Errors) {
    CurveRig rig;
    REQUIRE(rig.ready && rig.Override("m0", Forced));
    const CurveValue twice[] = {{rig.N("m0"), 1.0f}, {rig.N("m0"), 0.0f}};
    const CurveValue unnamed[] = {{Name{}, 1.0f}};
    const CurveValue endless[] = {{rig.N("m0"), platform::PlatformMath::Infinity<float>()}};
    CHECK(rig.OverrideError(twice) == ErrorCode::InvalidArgument);
    CHECK(rig.OverrideError(unnamed) == ErrorCode::InvalidArgument);
    CHECK(rig.OverrideError(endless) == ErrorCode::InvalidArgument);
    REQUIRE(rig.Advance());
    CHECK(rig.IsMorph(Forced));

    CurveRig game(WorldKind::Game);
    REQUIRE(game.ready);
    CHECK(game.OverrideError({}) == ErrorCode::Unsupported);
}

} // namespace skeletal_mesh_debug_curves_tests_file
} // namespace rocks::test

#endif
