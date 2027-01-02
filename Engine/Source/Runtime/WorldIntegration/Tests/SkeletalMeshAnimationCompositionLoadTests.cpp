#include "AnimationCompositionLoadTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>

#include <Base/InitializerList.h>

// 로드를 기다리는 컴포지션 재생의 시험이다(Docs/Design/AnimationComposition 6.2, 6.9절). 쿠킹
// 패키지를 손으로 돌리는 IO와 worker 위의 AssetManager로 읽는다. 순서는 모두 시험이 정한다.
namespace rocks::test {
namespace skeletal_mesh_animation_composition_load_tests_file {

using namespace composition_load_fixture;

// 로드를 기다렸다가 시작한다. 로드한 뒤에는 이 컴포넌트도 다른 컴포넌트도 부른 자리에서 시작한다.
TEST(SkeletalMeshCompositionLoad_WaitsThenStarts) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    AnimationCompositionPlayOptions options;
    options.playRate = 2.0f;
    const Handle first = rig.Play(Attack, options);
    REQUIRE(!first.IsNull());
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsLoading(first));
    CHECK(rig.Status(first)->asset == FixedId(Attack) && rig.Status(first)->playRate == 2.0f);
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> links(rig.allocator);
        return ErrorOf(c.JumpToAnimationCompositionSection(first, rig.N("End"))) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetNextAnimationCompositionSection(first, rig.N("End"), {})) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetAnimationCompositionPosition(first, 1.0f, false)) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.CopyAnimationCompositionLinkOverrides(first, links)) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetAnimationCompositionPlayRate(first, NAN)) ==
                   ErrorCode::InvalidArgument &&
               c.ActiveAnimationComposition(rig.N("DefaultGroup")).IsNull() &&
               c.SetAnimationCompositionPlayRate(first, 0.5f) &&
               c.SetAnimationCompositionPaused(first, true);
    }));
    CHECK(rig.IsLoading(first) && rig.Status(first)->paused);

    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(first, Kind::Started)}));
    REQUIRE(rig.Status(first));
    CHECK(!rig.IsLoading(first) && rig.Status(first)->paused &&
          rig.Status(first)->playRate == 0.5f && rig.Status(first)->section == rig.N("Default"));

    const Handle second = rig.Play(Attack);
    CHECK(!second.IsNull() && !rig.IsLoading(second));
    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && rig.Settle());
    const Handle resident = rig.PlayOn(twin, Attack);
    CHECK(!resident.IsNull() && other.Are({Change(resident, Kind::Started)}));
    REQUIRE(rig.With(twin, [&](SkeletalMeshComponent& c) noexcept {
        // 다른 컴포넌트의 핸들은 모르는 핸들이다.
        return ErrorOf(c.StopAnimationComposition(second)) == ErrorCode::StaleHandle &&
               !c.FindAnimationComposition(second) && c.StopAllAnimationCompositions();
    }));
    // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// 둘 다 로드를 기다리는 동안 맺은 관계가 시작한 뒤에 이어진다. leader를 읽지 못하면 풀린다.
TEST(SkeletalMeshCompositionLoad_Follow) {
    for (const bool failsLeader : {false, true}) {
        LoadRig rig;
        Recorder other(rig.allocator);
        ObjectHandle twin;
        REQUIRE(rig.ready && rig.SpawnHero() && rig.Spawn(HeroMesh, twin, other) && rig.Settle());
        const Handle follower = rig.Play(Attack);
        const Handle leader = rig.PlayOn(twin, failsLeader ? Broken : Combo);
        REQUIRE(!follower.IsNull() && !leader.IsNull());
        REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationCompositionPaused(follower, true) &&
                   c.FollowAnimationComposition(follower, twin, leader) &&
                   ErrorOf(c.SetAnimationCompositionPaused(follower, true)) ==
                       ErrorCode::Unsupported &&
                   ErrorOf(c.SetAnimationCompositionPlayRate(follower, 2.0f)) ==
                       ErrorCode::Unsupported;
        }));
        CHECK(rig.IsLoading(follower) && rig.Status(follower)->leader == leader &&
              !rig.Status(follower)->paused);
        REQUIRE(rig.Settle());
        CHECK(rig.recorder.Are({Change(follower, Kind::Started)}));
        // leader는 에셋의 배율 때문에 두 배로 간다.
        constexpr uint32 FrameCount = 8;
        for (uint32 frame = 0; frame < FrameCount; ++frame) {
            REQUIRE(rig.world->Tick(FrameSeconds));
        }

        const auto status = rig.Status(follower);
        REQUIRE(status);
        const float seconds = static_cast<float>(FrameCount * FrameSeconds);
        CHECK(status->position == (failsLeader ? seconds : seconds * ComboRateScale));
        CHECK(status->leader == (failsLeader ? Handle{} : leader));
        // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
        REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
    }
}

// Preload한 컴포지션은 부른 자리에서 시작한다.
TEST(SkeletalMeshCompositionLoad_Preload) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    CHECK(rig.recorder.seen.IsEmpty());
    const Handle handle = rig.Play(Attack);
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
}

// 로드한 자료와 도는 재생의 자료를 견준다. 새 자료가 와도 도는 재생은 시작할 때의 것을 쓴다.
TEST(SkeletalMeshCompositionLoad_LoadedData) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    using Loaded = Result<SharedPtr<const AnimationCompositionShared>>;
    const auto loaded = [&](uint64 id) noexcept {
        Loaded found = Loaded::Failure(ErrorCode::Unsupported);
        CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            found = c.LoadedAnimationComposition(FixedId(id));
            return true;
        }));
        return found;
    };
    const auto source = [&](Handle handle) noexcept {
        Optional<AnimationCompositionPlaySource> found;
        CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            found = c.FindAnimationCompositionSource(handle);
            return true;
        }));
        return found;
    };
    CHECK(loaded(Attack).Error() == ErrorCode::NotFound && !source({}));
    REQUIRE(rig.Preload(Attack));
    CHECK(loaded(Attack).Error() == ErrorCode::NotReady);
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(!source(handle));
    REQUIRE(rig.Settle());
    const Loaded first = loaded(Attack);
    REQUIRE(first && first.Value());
    const auto playing = source(handle);
    REQUIRE(playing);
    CHECK(playing->asset == FixedId(Attack) && playing->binding &&
          playing->data.Get() == static_cast<const AnimationCompositionData*>(first.Value().Get()));

    // 새 판이 온 것과 같다.
    auto next = SharedPtr<AnimationCompositionShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(next);
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedAnimationComposition(FixedId(Attack), next.Value()).IsOk();
    }));
    const Loaded second = loaded(Attack);
    REQUIRE(second);
    CHECK(second.Value().Get() == next.Value().Get());
    CHECK(source(handle) && source(handle)->data.Get() == playing->data.Get());

    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        AnimationCompositionBlendOverride cut;
        cut.time = 0.0f;
        return c.StopAnimationComposition(handle, cut).IsOk();
    }) && rig.world->Tick(FrameSeconds));
    CHECK(!source(handle));

    // 로드하지 못한 것과 클립의 항목은 컴포지션의 자료가 아니다.
    CHECK(!rig.Play(Broken).IsNull() && rig.Settle());
    CHECK(loaded(Broken).Error() == ErrorCode::NotFound);
    REQUIRE(rig.PreloadClip(HeroClip) && rig.Settle());
    CHECK(loaded(HeroClip).Error() == ErrorCode::TypeMismatch);
}

// 기다리는 동안 정지하면 시작하지 않는다. 그룹 정지는 그룹을 알게 됐을 때 판단한다.
TEST(SkeletalMeshCompositionLoad_StopWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle stopped = rig.Play(Attack);
    REQUIRE(!stopped.IsNull() && rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(stopped).IsOk();
    }));
    CHECK(rig.recorder.Are({NotStarted(stopped, Reason::Stopped)}) && !rig.Status(stopped));
    rig.recorder.Clear();

    const Handle body = rig.Play(Attack);
    const Handle face = rig.Play(Wave);
    REQUIRE(!body.IsNull() && !face.IsNull());
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationCompositionsInGroup(rig.N("DefaultGroup")).IsOk();
    }));
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsLoading(body));
    // 정지한 뒤에 부른 재생은 걸리지 않는다.
    const Handle later = rig.Play(Combo);
    REQUIRE(!later.IsNull() && rig.Settle());
    CHECK(rig.recorder.seen.Size() == 3 && rig.recorder.Has(Change(face, Kind::Started)) &&
          rig.recorder.Has(Change(later, Kind::Started)));
    CHECK(rig.recorder.Has(NotStarted(body, Reason::Stopped)) && !rig.Status(body));

    rig.recorder.Clear();
    REQUIRE(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions().IsOk();
    }));
    CHECK(rig.recorder.Count(Kind::BlendingOut) == 2);
}

// 같은 그룹의 나중 재생이 기다리던 재생을 대신한다.
TEST(SkeletalMeshCompositionLoad_ReplaceWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle first = rig.Play(Attack);
    const Handle second = rig.Play(Attack);
    REQUIRE(!first.IsNull() && !second.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(first, Reason::Replaced), Change(second, Kind::Started)}));

    // 나중 재생이 먼저 시작했으면 이미 끝났어도 센다.
    rig.recorder.Clear();
    const Handle waiting = rig.Play(Combo);
    const Handle started = rig.Play(Attack);
    REQUIRE(rig.IsLoading(waiting) && !rig.IsLoading(started));
    AnimationCompositionBlendOverride instant;
    instant.time = 0.0f;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        TickContext context;
        const bool stopped = c.StopAllAnimationCompositions().IsOk();
        context.deltaSeconds = 1.0;
        context.frameIndex = 1;
        c.OnTick(context);
        return stopped;
    }));
    // StopAll은 기다리는 재생도 취소한다.
    CHECK(rig.recorder.Has(NotStarted(waiting, Reason::Stopped)));

    rig.recorder.Clear();
    const Handle again = rig.Play(Combo);
    const Handle quick = rig.Play(Attack);
    REQUIRE(rig.IsLoading(again) && !quick.IsNull());
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        TickContext context;
        const bool stopped = c.StopAnimationComposition(quick, instant).IsOk();
        context.deltaSeconds = 1.0;
        context.frameIndex = 2;
        c.OnTick(context);
        return stopped;
    }));
    CHECK(!rig.Status(quick) && rig.IsLoading(again));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Has(NotStarted(again, Reason::Replaced)));

    // stopOthersInGroup을 끈 재생은 대신하지 않는다.
    rig.recorder.Clear();
    AnimationCompositionPlayOptions together;
    together.stopOthersInGroup = false;
    const Handle left = rig.Play(FirstFiller, together);
    const Handle right = rig.Play(FirstFiller, together);
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(left, Kind::Started), Change(right, Kind::Started)}));

    // 늦게 시작한 재생은 먼저 요청한 재생만 끊는다.
    rig.recorder.Clear();
    const Handle late = rig.Play(FirstFiller + 1);
    const Handle newer = rig.Play(FirstFiller, together);
    REQUIRE(rig.IsLoading(late) && !newer.IsNull() && rig.Settle());
    CHECK(rig.recorder.Has(Change(late, Kind::Started)));
    CHECK(rig.recorder.Has(Change(left, Kind::BlendingOut, true)));
    CHECK(rig.recorder.Has(Change(right, Kind::BlendingOut, true)));
    CHECK(!rig.recorder.Has(Change(newer, Kind::BlendingOut, true)));
}

// root motion이 있는 재생은 그룹이 달라도 하나만 활성이고 나중에 요청한 것이 이긴다.
TEST(SkeletalMeshCompositionLoad_RootMotionReplacement) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle first = rig.Play(Dash);
    const Handle second = rig.Play(Slide);
    REQUIRE(!first.IsNull() && !second.IsNull() && rig.Settle());
    // 어느 쪽을 먼저 로드하든 나중에 요청한 쪽만 남는다.
    CHECK(rig.Status(second) && rig.Status(second)->phase == AnimationCompositionBlendPhase::In);
    const auto left = rig.Status(first);
    CHECK(!left || left->phase == AnimationCompositionBlendPhase::Stopped);
}

// root motion이 있는 나중 재생이 먼저 시작했으면 기다리던 쪽은 시작하지 않는다.
TEST(SkeletalMeshCompositionLoad_RootMotionLateStart) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Slide) && rig.Settle());
    const Handle waiting = rig.Play(Dash);
    const Handle started = rig.Play(Slide);
    REQUIRE(rig.IsLoading(waiting) && !rig.IsLoading(started) && rig.Settle());
    CHECK(
        rig.recorder.Are({Change(started, Kind::Started), NotStarted(waiting, Reason::Replaced)}));
}

// 로드하고 보니 시작할 수 없으면 이유와 함께 알린다.
TEST(SkeletalMeshCompositionLoad_Failures) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle broken = rig.Play(Broken);
    REQUIRE(!broken.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(broken, Reason::LoadFailed)}) && !rig.Status(broken));

    rig.recorder.Clear();
    const Handle foreign = rig.Play(Foreign);
    REQUIRE(!foreign.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(foreign, Reason::SkeletonMismatch)}));
    // 이제는 바로 알 수 있다.
    CHECK(rig.Play(Foreign).IsNull() && rig.lastError == ErrorCode::TypeMismatch);

    rig.recorder.Clear();
    AnimationCompositionPlayOptions options;
    options.startSection = rig.N("Missing");
    const Handle unknown = rig.Play(Attack, options);
    REQUIRE(!unknown.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(unknown, Reason::InvalidOptions)}));

    // 스켈레톤에 없는 본별 블렌드 프로필도 시작할 때 알린다.
    rig.recorder.Clear();
    AnimationCompositionPlayOptions profiled;
    profiled.blendIn = AnimationCompositionBlendOverride{};
    profiled.blendIn->boneProfile = rig.N("Missing");
    const Handle unprofiled = rig.Play(Combo, profiled);
    REQUIRE(!unprofiled.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(unprofiled, Reason::InvalidOptions)}));

    // 컴포지션이 아닌 에셋이다.
    rig.recorder.Clear();
    const Handle wrong = rig.Play(BlendCurve);
    REQUIRE(!wrong.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(wrong, Reason::LoadFailed)}));
}

// LoadFailed 처리기가 다시 재생하면 새로 로드한다.
TEST(SkeletalMeshCompositionLoad_RetryInsideHandler) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const auto reference = rig.Soft<AnimationComposition>(Attack);
    SkeletalMeshComponent* target = nullptr;
    Handle retried;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.reason == Reason::LoadFailed) {
                    auto played = target->PlayAnimationComposition(reference);
                    retried = played ? played.Value() : Handle{};
                }
            })
            .IsOk();
    }));
    const Handle broken = rig.Play(Broken);
    REQUIRE(!broken.IsNull() && rig.Settle() && rig.Settle());
    CHECK(
        rig.recorder.Are({NotStarted(broken, Reason::LoadFailed), Change(retried, Kind::Started)}));
}

// 메시를 기다리는 재생은 메시가 오면 요청한 순서로 시작한다.
TEST(SkeletalMeshCompositionLoad_WaitsForMesh) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Preload(Wave) &&
            rig.Settle());
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    const Handle face = rig.Play(Wave);
    const Handle body = rig.Play(Attack);
    REQUIRE(rig.IsLoading(face) && rig.IsLoading(body) && rig.Settle());
    CHECK(rig.recorder.Are({Change(face, Kind::Started), Change(body, Kind::Started)}));

    // 진행 중인 재생은 끝나고 기다리던 재생은 취소된다.
    rig.recorder.Clear();
    const Handle waiting = rig.Play(Combo);
    REQUIRE(rig.IsLoading(waiting) && rig.SetMesh(rig.hero, BrokenMesh));
    CHECK(rig.recorder.Count(Kind::Ended) == 2 &&
          rig.recorder.Has(NotStarted(waiting, Reason::ComponentReset)));
    CHECK(rig.recorder.IsBefore(AllEnded(), NotStarted(waiting, Reason::ComponentReset)));

    // 메시를 로드하지 못하면 끝없이 기다리지 않는다.
    rig.recorder.Clear();
    const Handle lost = rig.Play(Attack);
    REQUIRE(rig.IsLoading(lost) && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(lost, Reason::LoadFailed)}));
    CHECK(rig.Play(Attack).IsNull() && rig.lastError == ErrorCode::NotReady);
}

// 메시를 바꿀 때 Ended 처리기가 다시 재생하면 새 메시를 기다렸다가 시작한다.
TEST(SkeletalMeshCompositionLoad_ReplayDuringMeshChange) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    const auto reference = rig.Soft<AnimationComposition>(Attack);
    SkeletalMeshComponent* target = nullptr;
    Handle again;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.kind == Kind::Ended && again.IsNull()) {
                    auto played = target->PlayAnimationComposition(reference);
                    again = played ? played.Value() : Handle{};
                }
            })
            .IsOk();
    }));
    const Handle first = rig.Play(Attack);
    REQUIRE(!first.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    CHECK(rig.recorder.Are({Change(first, Kind::Ended, true), AllEnded()}));
    REQUIRE(!again.IsNull() && rig.IsLoading(again));
    rig.recorder.Clear();
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(again, Kind::Started)}));
}

// 같은 메시의 새 사본이 오면 진행 중인 재생만 끝나고 기다리던 재생은 이어서 기다린다.
TEST(SkeletalMeshCompositionLoad_MeshReload) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Wave) && rig.Settle());
    const Handle playing = rig.Play(Wave);
    const Handle waiting = rig.Play(Attack);
    REQUIRE(!playing.IsNull() && rig.IsLoading(waiting));
    rig.recorder.Clear();
    const SharedPtr<const SkinnedMeshShared> mesh = rig.NewHeroMeshCopy();
    REQUIRE(mesh);
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(FixedId(HeroMesh), mesh).IsOk();
    }));
    CHECK(rig.recorder.Are({Change(playing, Kind::Ended, true), AllEnded()}));
    REQUIRE(rig.IsLoading(waiting) && rig.Settle());
    CHECK(rig.recorder.Has(Change(waiting, Kind::Started)));
}

// 기다리는 재생의 배율도 에셋의 배율을 알면 곱까지 검사한다.
TEST(SkeletalMeshCompositionLoad_WaitingPlayRate) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Combo) && rig.Settle() &&
            rig.SetMesh(rig.hero, TwinMesh));
    const Handle waiting = rig.Play(Combo);
    REQUIRE(rig.IsLoading(waiting));
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.SetAnimationCompositionPlayRate(waiting, NumericLimits<float>::Max())) ==
               ErrorCode::InvalidArgument;
    }));
    CHECK(rig.Status(waiting)->playRate == 1.0f);
}

// 기다리는 동안 애니메이션을 끄면 시작하고 멈춰 있다가 다시 켜면 이어진다.
TEST(SkeletalMeshCompositionLoad_DisabledWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle handle = rig.Play(Attack);
    auto step = [&](bool enable, uint64 frame) noexcept {
        return rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            c.SetEnableAnimation(enable);
            TickContext context;
            context.deltaSeconds = 0.5;
            context.frameIndex = frame;
            c.OnTick(context);
            return true;
        });
    };
    REQUIRE(rig.IsLoading(handle) && step(false, 1) && rig.Settle());
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
    REQUIRE(step(false, 2) && rig.Status(handle));
    CHECK(rig.Status(handle)->position == 0.0f);
    REQUIRE(step(true, 3) && rig.Status(handle));
    CHECK(rig.Status(handle)->position == 0.5f);
}

// 기다리는 동안에도 덮어쓴 autoBlendOut을 갖고 있다. 끝에 닿아도 정지할 때까지 머문다.
TEST(SkeletalMeshCompositionLoad_HoldAtEnd) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    AnimationCompositionPlayOptions options;
    options.autoBlendOut = false;
    options.playRate = 16.0f;
    const Handle handle = rig.Play(Attack, options);
    REQUIRE(rig.IsLoading(handle) && rig.Settle());
    REQUIRE(rig.Status(handle) && !rig.IsLoading(handle));
    CHECK(!rig.Status(handle)->autoBlendOut);
    // 0.5초 동안 8초를 지나므로 블렌드 인이 끝나고 끝에 닿는다.
    constexpr uint32 Frames = 32;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        REQUIRE(rig.world->Tick(FrameSeconds));
    }

    REQUIRE(rig.Status(handle));
    CHECK(rig.Status(handle)->reachedEnd && rig.Status(handle)->weight == 1.0f);
}

// 이어 받을 상태의 섹션 연결은 부른 자리에서 복사한다.
TEST(SkeletalMeshCompositionLoad_ResumeWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Name section = rig.N("Default");
    Handle handle;
    {
        AnimationCompositionLink links[] = {{section, section}};
        AnimationCompositionPlayOptions options;
        options.startPosition = 0.5f;
        options.resume = AnimationCompositionResume{};
        options.resume->paused = true;
        options.resume->phase = AnimationCompositionBlendPhase::In;
        options.resume->blend.time = BlendTime;
        options.resume->blend.easing = BlendEasing::Linear;
        options.resume->blendElapsed = BlendTime;
        options.resume->linkOverrides = links;
        handle = rig.Play(Attack, options);
        links[0] = {};
    }

    REQUIRE(rig.IsLoading(handle) && rig.Status(handle)->paused && rig.Settle());
    REQUIRE(rig.Status(handle) && !rig.IsLoading(handle));
    CHECK(rig.Status(handle)->paused && rig.Status(handle)->position == 0.5f &&
          rig.Status(handle)->weight == 1.0f);
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> copied(rig.allocator);
        return c.CopyAnimationCompositionLinkOverrides(handle, copied) && copied.Size() == 1 &&
               copied[0].section == section && copied[0].nextSection == section;
    }));
}

// 정지한 재생은 그 통지를 내는 동안 로드가 끝나도 시작하지 않는다.
TEST(SkeletalMeshCompositionLoad_StoppedNeverStarts) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    auto made = SharedPtr<AnimationCompositionShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(made);
    made.Value()->skeleton = FixedId(HeroSkeleton);
    made.Value()->slotGroup = rig.N("DefaultGroup");
    made.Value()->length = CompositionLength;
    AnimationCompositionSection only;
    only.name = rig.N("Default");
    REQUIRE(made.Value()->sections.TryPushBack(only));
    const SharedPtr<const AnimationCompositionShared> shared = made.Value();
    SkeletalMeshComponent* target = nullptr;
    bool applied = false;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.composition == FixedId(Attack)) {
                    applied =
                        target->ApplyLoadedAnimationComposition(FixedId(Combo), shared).IsOk();
                }
            })
            .IsOk();
    }));
    const Handle first = rig.Play(Attack);
    const Handle second = rig.Play(Combo);
    REQUIRE(rig.IsLoading(first) && rig.IsLoading(second));
    REQUIRE(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions().IsOk();
    }));
    CHECK(applied);
    CHECK(rig.recorder.Are(
        {NotStarted(first, Reason::Stopped), NotStarted(second, Reason::Stopped)}));
}

// 재생의 할당 실패: 진행 중인 재생과 항목은 그대로이고 통지도 없다. 로드해 둔 에셋과 로드해야 하는
// 에셋을 모두 본다.
TEST(SkeletalMeshCompositionLoad_PlayAllocationFailures) {
    for (const bool resident : {true, false}) {
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) &&
                (!resident || rig.Preload(Combo)) && rig.Settle());
        const Handle first = rig.Play(Attack);
        REQUIRE(!first.IsNull());
        rig.recorder.Clear();
        uint32 failures = 0;
        Handle second;
        for (uint64 attempt = 1; second.IsNull(); ++attempt) {
            rig.failing.FailOnAttempt(attempt);
            second = rig.Play(Combo);
            rig.failing.DisableFailure();
            if (!second.IsNull()) {
                break;
            }

            REQUIRE(rig.lastError == ErrorCode::OutOfMemory);
            CHECK(rig.recorder.seen.IsEmpty() && rig.Status(first) &&
                  rig.Status(first)->phase == AnimationCompositionBlendPhase::In);
            ++failures;
        }

        CHECK(failures >= 1);
        REQUIRE(rig.Settle());
        CHECK(rig.recorder.Has(Change(second, Kind::Started)) &&
              rig.recorder.Has(Change(first, Kind::BlendingOut, true)));
    }
}

// 컴포넌트가 사라지면 기다리던 재생을 취소하고 쥔 에셋을 모두 놓는다.
TEST(SkeletalMeshCompositionLoad_Unregister) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Wave) && rig.Settle());
    const Handle waiting = rig.Play(Attack);
    REQUIRE(rig.IsLoading(waiting) && rig.world->DestroyComponent(rig.hero));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.recorder.Are({NotStarted(waiting, Reason::ComponentReset)}));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.seen.Size() == 1);
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
}

// 커브 덮어쓰기는 로드돼 있어야 하고, 부른 순간에 사본을 만든다.
TEST(SkeletalMeshCompositionLoad_CustomBlendCurve) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    AnimationCompositionPlayOptions options;
    options.blendIn = AnimationCompositionBlendOverride{};
    options.blendIn->easing = BlendEasing::Custom;
    options.blendIn->customCurve = FixedId(BlendCurve);
    CHECK(rig.Play(Attack, options).IsNull() && rig.lastError == ErrorCode::NotReady);

    AssetRequest request;
    request.id = FixedId(BlendCurve);
    request.expectedType = GeneratedType<FloatCurveAsset>::Id();
    auto ticket = rig.manager->RequestAsset(request);
    REQUIRE(ticket && rig.Settle());
    const Handle handle = rig.Play(Attack, options);
    REQUIRE(!handle.IsNull());
    CHECK(rig.Status(handle)->blendEasing == BlendEasing::Custom);

    // 커브가 아닌 에셋이다.
    options.blendIn->customCurve = FixedId(HeroMesh);
    CHECK(rig.Play(Attack, options).IsNull() && rig.lastError == ErrorCode::TypeMismatch);
}

// 항목이 모두 로드를 기다리면 더 받지 않는다. 하나라도 시작하면 다시 받는다.
TEST(SkeletalMeshCompositionLoad_Capacity) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    AnimationCompositionPlayOptions together;
    together.stopOthersInGroup = false;
    for (uint64 index = 0; index + 1 < FillerCount; ++index) {
        REQUIRE(!rig.Play(FirstFiller + index, together).IsNull());
    }

    const uint64 last = FirstFiller + FillerCount - 1;
    CHECK(rig.Play(last, together).IsNull() && rig.lastError == ErrorCode::CapacityExceeded);
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Count(Kind::Started) == FillerCount - 1);
    // 없는 에셋을 재생해도 가장 오래된 항목을 놓지 않는다.
    CHECK(rig.Play(Unknown, together).IsNull() && rig.lastError == ErrorCode::NotFound);
    const Handle oldest = rig.Play(FirstFiller, together);
    CHECK(!oldest.IsNull() && !rig.IsLoading(oldest));

    const Handle handle = rig.Play(last, together);
    REQUIRE(!handle.IsNull() && rig.Settle());
    CHECK(rig.recorder.Has(Change(handle, Kind::Started)));
    // 이제 두 번째 항목이 밀려났다.
    const Handle evicted = rig.Play(FirstFiller + 1, together);
    CHECK(!evicted.IsNull() && rig.IsLoading(evicted));
}

} // namespace skeletal_mesh_animation_composition_load_tests_file
} // namespace rocks::test
