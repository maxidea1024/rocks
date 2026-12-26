#include "AnimationCompositionLoadTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/PreviewBaseClipState.h>

#include <Base/InitializerList.h>

// 쿠킹한 애니메이션 블렌드를 읽어 단일 재생에 넣는 시험이다(Docs/Design/AnimationBlend 6.6,
// 8.2절).
namespace rocks::test {
namespace skeletal_mesh_animation_blend_load_tests_file {

using namespace composition_load_fixture;

// 블렌드를 읽을 때의 기록 수다.
class BlendLogs final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        markers += message.Contains("has sync markers in a different order", Exact) ? 1 : 0;
        unreadable += message.Contains("could not be read", Exact) ? 1 : 0;
        mismatched += message.Contains("failed to load: TypeMismatch", Exact) ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 markers = 0;
    uint32 unreadable = 0;
    uint32 mismatched = 0;
};

// 시험 동안의 기록을 BlendLogs로 보낸다. 앞 시험이 남긴 기록은 먼저 버린다.
struct LogCapture {
    LogCapture() noexcept : drained(Drain(allocator)), system(allocator, Config()), scope(system) {
        ready = system.Start().IsOk() && system.AddSink(logs).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope installed(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    const BlendLogs& Pumped() noexcept {
        (void)system.Pump();
        return logs;
    }

    BlendLogs logs;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope scope;
    bool ready = false;
};

bool PlayOn(LoadRig& rig, ObjectHandle component, uint64 asset) noexcept {
    const auto reference = rig.Soft<AnimationAsset>(asset);
    return rig.With(component, [&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(reference, true).IsOk();
    });
}

const AnimationBlendShared* BlendOf(LoadRig& rig, ObjectHandle component) noexcept {
    const AnimationBlendShared* blend = nullptr;
    (void)rig.With(component, [&](SkeletalMeshComponent& c) noexcept {
        blend = c.LoadedAnimationBlend();
        return true;
    });
    return blend;
}

// 읽은 자료를 같은 에셋을 쓰는 컴포넌트가 나눠 쓴다. 로드 전의 입력으로 시작한다.
TEST(SkeletalMeshBlendLoad_SharesData) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && PlayOn(rig, rig.hero, Locomotion));
    CHECK(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.IsClipLoadPending() && c.LoadedAnimationBlend() == nullptr &&
               c.SetAnimationBlendInput(Vec2(1.0f, 0.0f)).IsOk();
    }));
    REQUIRE(rig.Settle());
    const AnimationBlendShared* blend = BlendOf(rig, rig.hero);
    REQUIRE(blend != nullptr);
    CHECK(blend->samples.Size() == 2 && blend->clips.Size() == 2 && blend->hasRootMotion &&
          blend->skeleton == FixedId(HeroSkeleton));
    CHECK(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return !c.IsClipLoadPending() && c.LoadedClip() == nullptr && c.HasClipBinding() &&
               c.IsPlaying() && c.SmoothedAnimationBlendInput() == Vec2(1.0f, 0.0f);
    }));

    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && PlayOn(rig, twin, Locomotion) && rig.Settle());
    CHECK(BlendOf(rig, twin) == blend);
    // 한쪽이 놓아도 다른 쪽은 그대로다.
    REQUIRE(PlayOn(rig, rig.hero, HeroClip) && rig.Settle());
    CHECK(BlendOf(rig, rig.hero) == nullptr && BlendOf(rig, twin) == blend);
    CHECK(rig.With(rig.hero,
                   [](SkeletalMeshComponent& c) noexcept { return c.LoadedClip() != nullptr; }));
    // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// 로드하는 동안 에셋을 바꾸면 마지막 것만 재생한다.
TEST(SkeletalMeshBlendLoad_LatestWins) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && PlayOn(rig, rig.hero, Locomotion) &&
            PlayOn(rig, rig.hero, HeroClip) && rig.Settle());
    CHECK(BlendOf(rig, rig.hero) == nullptr);
    REQUIRE(PlayOn(rig, rig.hero, HeroClip) && PlayOn(rig, rig.hero, Locomotion) && rig.Settle());
    CHECK(BlendOf(rig, rig.hero) != nullptr);
    CHECK(rig.With(rig.hero,
                   [](SkeletalMeshComponent& c) noexcept { return c.LoadedClip() == nullptr; }));
}

// 마커의 순서가 다르다는 경고는 자료를 읽을 때 한 번만 나온다.
TEST(SkeletalMeshBlendLoad_MarkerWarning) {
    LogCapture capture;
    LoadRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SpawnHero());
    REQUIRE(PlayOn(rig, rig.hero, Locomotion) && rig.Settle());
    CHECK(capture.Pumped().markers == 0);
    REQUIRE(PlayOn(rig, rig.hero, Unmatched) && rig.Settle());
    const AnimationBlendShared* blend = BlendOf(rig, rig.hero);
    REQUIRE(blend != nullptr);
    CHECK(blend->markers.mismatchedSample == 1 && capture.Pumped().markers == 1);

    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && PlayOn(rig, twin, Unmatched) && rig.Settle());
    CHECK(BlendOf(rig, twin) == blend && capture.Pumped().markers == 1);
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// 읽을 수 없는 블렌드와 단일 재생에 쓸 수 없는 에셋은 기록을 남기고 참조 pose로 둔다.
TEST(SkeletalMeshBlendLoad_Failures) {
    LogCapture capture;
    LoadRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SpawnHero());
    REQUIRE(PlayOn(rig, rig.hero, EmptyBlend) && rig.Settle());
    CHECK(capture.Pumped().unreadable == 1 && capture.Pumped().mismatched == 0);
    REQUIRE(PlayOn(rig, rig.hero, Attack) && rig.Settle());
    CHECK(capture.Pumped().mismatched == 1);
    CHECK(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.LoadedAnimationBlend() == nullptr && c.LoadedClip() == nullptr &&
               !c.HasClipBinding() && !c.AnimationLength();
    }));
}

// 자리를 잡다가 실패하면 아무것도 재생하지 않고, 다시 넣으면 재생한다.
TEST(SkeletalMeshBlendLoad_OutOfMemory) {
    LoadRig source;
    REQUIRE(source.ready && source.SpawnHero() && PlayOn(source, source.hero, Locomotion) &&
            source.Settle());
    const AnimationBlendShared* loaded = BlendOf(source, source.hero);
    REQUIRE(loaded != nullptr);
    constexpr uint32 MaxFailures = 200;
    uint32 failures = 0;
    bool completed = false;
    for (uint32 attempt = 1; attempt <= MaxFailures && !completed; ++attempt) {
        // 컴포넌트가 잡은 자리가 다음 시도에 남지 않게 매번 새로 만든다.
        ObjectHandle component;
        Recorder recorder(source.allocator);
        REQUIRE(source.Spawn(HeroMesh, component, recorder) && source.Settle() &&
                PlayOn(source, component, Locomotion));
        auto copy = SharedPtr<AnimationBlendShared>::TryMake(source.allocator, source.allocator);
        REQUIRE(copy);
        AnimationBlendShared& blend = *copy.Value();
        blend.skeleton = loaded->skeleton;
        REQUIRE(blend.clips.TryAppend(loaded->clips.View()) &&
                blend.axes.TryAppend(loaded->axes.View()) &&
                blend.samples.TryAppend(loaded->samples.View()) &&
                BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), false,
                                          AnimationBlendDiagonal::Tangential, blend.layout));
        const SharedPtr<const AnimationBlendShared> shared(copy.Value());
        REQUIRE(source.With(component, [&](SkeletalMeshComponent& c) noexcept {
            source.failing.FailFromAttempt(attempt);
            const ErrorCode error =
                ErrorOf(c.ApplyLoadedAnimationBlend(FixedId(Locomotion), shared));
            const bool failed = source.failing.Attempts() >= attempt;
            source.failing.DisableFailure();
            completed = !failed;
            failures += failed ? 1 : 0;
            if (error != ErrorCode::None) {
                CHECK(error == ErrorCode::OutOfMemory && c.LoadedAnimationBlend() == nullptr);
            }

            return c.ApplyLoadedAnimationBlend(FixedId(Locomotion), shared).IsOk() &&
                   c.HasClipBinding() && c.LoadedAnimationBlend() == shared.Get();
        }));
        REQUIRE(source.world->DestroyComponent(component) && source.world->Tick(FrameSeconds) &&
                source.Settle());
    }

    CHECK(completed && failures > 0);
}

#if ROCKS_WITH_EDITOR_DATA
struct BaseView {
    const AnimationClipShared* clip = nullptr;
    PreviewBaseClipState state = PreviewBaseClipState::None;

    bool operator==(const BaseView&) const noexcept = default;
};

BaseView BaseOf(LoadRig& rig) noexcept {
    BaseView view;
    (void)rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        view = {c.LoadedPreviewBaseClip(), c.PreviewBaseState()};
        return true;
    });
    return view;
}

bool IsBase(LoadRig& rig, const AnimationClipShared* clip, PreviewBaseClipState state) noexcept {
    return BaseOf(rig) == BaseView{clip, state};
}

ErrorCode SetBase(LoadRig& rig, uint64 asset) noexcept {
    const auto reference = rig.Soft<AnimationClip>(asset);
    ErrorCode error = ErrorCode::OutOfMemory;
    (void)rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        error = ErrorOf(c.SetPreviewBaseClip(reference));
        return true;
    });
    return error;
}

// 미리 보기 바탕을 로드하는 동안에는 전의 것을 쓰고, 실패하면 참조 pose로 돌아간다.
TEST(SkeletalMeshBlendLoad_PreviewBase) {
    using State = PreviewBaseClipState;
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && PlayOn(rig, rig.hero, HeroClip) && rig.Settle());
    REQUIRE(SetBase(rig, HeroClip) == ErrorCode::None);
    CHECK(IsBase(rig, nullptr, State::Loading));
    REQUIRE(rig.Settle());
    const BaseView hero = BaseOf(rig);
    CHECK(hero.state == State::Ready);
    // 단일 재생과 사본을 나눠 쓰고, 서로 다른 자리에 로드한다.
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return hero.clip != nullptr && c.LoadedClip() == hero.clip;
    }));
    REQUIRE(PlayOn(rig, rig.hero, Locomotion) && rig.Settle());
    CHECK(BaseOf(rig) == hero && BlendOf(rig, rig.hero) != nullptr);

    REQUIRE(SetBase(rig, MovingClip) == ErrorCode::None);
    CHECK(IsBase(rig, hero.clip, State::Loading));
    REQUIRE(rig.Settle());
    const BaseView moving = BaseOf(rig);
    CHECK(moving.state == State::Ready && moving.clip != hero.clip);

    // 로드하는 동안 또 바꾸면 마지막 것만 남는다.
    REQUIRE(SetBase(rig, HeroClip) == ErrorCode::None &&
            SetBase(rig, MovingClip) == ErrorCode::None && rig.Settle());
    CHECK(BaseOf(rig).state == State::Ready && BaseOf(rig).clip->rootMotion.enable);

    // 클립이 아닌 에셋, 매니페스트에 없는 에셋, 스켈레톤이 다른 클립이다.
    REQUIRE(SetBase(rig, Locomotion) == ErrorCode::None && rig.Settle());
    CHECK(IsBase(rig, nullptr, State::Failed));
    REQUIRE(SetBase(rig, Unknown) == ErrorCode::None && rig.Settle());
    CHECK(IsBase(rig, nullptr, State::Failed));
    REQUIRE(SetBase(rig, OtherClip) == ErrorCode::None && rig.Settle());
    CHECK(BaseOf(rig).state == State::Failed);

    // 로드하는 동안 빼면 늦은 사본이 들어오지 않는다.
    REQUIRE(SetBase(rig, HeroClip) == ErrorCode::None && SetBase(rig, 0) == ErrorCode::None &&
            rig.Settle());
    CHECK(IsBase(rig, nullptr, State::None) && BlendOf(rig, rig.hero) != nullptr);
}

// 등록하기 전에 준 바탕은 등록할 때 로드한다. 등록을 푼 컴포넌트의 요청은 남지 않는다.
TEST(SkeletalMeshBlendLoad_PreviewBaseBeforeRegister) {
    using State = PreviewBaseClipState;
    LoadRig rig;
    REQUIRE(rig.ready);
    auto actor = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(actor);
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(actor.Value());
    REQUIRE(added);
    rig.hero = added.Value();
    REQUIRE(rig.SetMesh(rig.hero, HeroMesh) && SetBase(rig, HeroClip) == ErrorCode::None);
    CHECK(IsBase(rig, nullptr, State::Loading));
    // 요청하지 않았으므로 기다려도 오지 않는다.
    REQUIRE(rig.Settle());
    CHECK(IsBase(rig, nullptr, State::Loading));

    REQUIRE(rig.world->FinishSpawning(actor.Value()) && rig.Settle());
    CHECK(BaseOf(rig).state == State::Ready && BaseOf(rig).clip != nullptr);

    REQUIRE(SetBase(rig, MovingClip) == ErrorCode::None && rig.world->DestroyComponent(rig.hero) &&
            rig.world->Tick(FrameSeconds));
    CHECK(rig.Settle());
}

// 자리를 잡다가 실패하면 앞의 바탕이 남거나, 요청하지 못한 것으로 끝난다.
TEST(SkeletalMeshBlendLoad_PreviewBaseOutOfMemory) {
    using State = PreviewBaseClipState;
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && PlayOn(rig, rig.hero, Locomotion) && rig.Settle());
    constexpr uint32 MaxFailures = 100;
    uint32 failures = 0;
    bool completed = false;
    for (uint32 attempt = 1; attempt <= MaxFailures && !completed; ++attempt) {
        REQUIRE(SetBase(rig, 0) == ErrorCode::None);
        rig.failing.FailFromAttempt(attempt);
        const ErrorCode error = SetBase(rig, HeroClip);
        completed = rig.failing.Attempts() < attempt;
        rig.failing.DisableFailure();
        failures += completed ? 0 : 1;
        const State state = BaseOf(rig).state;
        CHECK(error == ErrorCode::None
                  ? state == State::Loading || (!completed && state == State::Failed)
                  : error == ErrorCode::OutOfMemory && state == State::None);
    }

    CHECK(completed && failures > 0 && rig.Settle() && BaseOf(rig).state == State::Ready);
}
#endif

} // namespace skeletal_mesh_animation_blend_load_tests_file
} // namespace rocks::test
