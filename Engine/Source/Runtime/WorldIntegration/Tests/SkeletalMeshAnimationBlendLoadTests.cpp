#include "AnimationCompositionLoadTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>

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

} // namespace skeletal_mesh_animation_blend_load_tests_file
} // namespace rocks::test
