#include "AnimationCompositionLoadTestSupport.h"

#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Core/Move.h>

#include <Base/InitializerList.h>

// 로드를 기다리는 클립 재생의 시험이다(Docs/Design/AnimationComposition 6.10, 11.2절).
namespace rocks::test {
namespace skeletal_mesh_slot_clip_load_tests_file {

using namespace composition_load_fixture;
using composition_test::EditClip;
using composition_test::NewCompositionClip;

// 로드를 기다렸다가 시작한다. 로드한 뒤에는 이 컴포넌트도 다른 컴포넌트도 부른 자리에서 시작한다.
TEST(SkeletalMeshSlotClipLoad_WaitsThenStarts) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    ClipInSlotOptions options;
    options.loopCount = 2.0f;
    options.startPosition = 3.0f;
    const Handle first = rig.PlayClip(HeroClip, "DefaultSlot", options);
    REQUIRE(!first.IsNull());
    CHECK(rig.IsLoading(first) && rig.recorder.seen.IsEmpty());
    CHECK(rig.Status(first)->asset == FixedId(HeroClip));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(first, Kind::Started)}));
    REQUIRE(rig.Status(first));
    CHECK(rig.Status(first)->position == 3.0f && rig.Status(first)->section == rig.N("Default"));

    const Handle second = rig.PlayClip(HeroClip, "Mouth");
    CHECK(!second.IsNull() && !rig.IsLoading(second) && rig.Status(first));
    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && rig.Settle());
    const Handle resident = rig.PlayClipOn(twin, HeroClip, "DefaultSlot");
    CHECK(!resident.IsNull() && other.Are({Change(resident, Kind::Started)}));
    // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// 메시도 함께 기다린다. 자료를 미리 만들어 둔 재생도 메시가 와야 시작한다.
TEST(SkeletalMeshSlotClipLoad_WaitsForMesh) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.Spawn(HeroMesh, rig.hero, rig.recorder));
    const Handle early = rig.PlayClip(HeroClip, "DefaultSlot");
    REQUIRE(!early.IsNull() && rig.IsLoading(early) && rig.Settle());
    CHECK(rig.recorder.Are({Change(early, Kind::Started)}));

    // 클립은 로드돼 있고 메시만 새로 기다린다.
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    rig.recorder.Clear();
    const Handle late = rig.PlayClip(HeroClip, "Mouth");
    REQUIRE(!late.IsNull() && rig.IsLoading(late) && rig.Settle());
    CHECK(rig.recorder.Are({Change(late, Kind::Started)}));
}

TEST(SkeletalMeshSlotClipLoad_Preload) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.PreloadClip(HeroClip) && rig.Settle());
    CHECK(rig.recorder.seen.IsEmpty());
    const Handle handle = rig.PlayClip(HeroClip, "DefaultSlot");
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
}

// 로드한 뒤에야 아는 오류는 이유와 함께 알린다.
TEST(SkeletalMeshSlotClipLoad_LateFailures) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle unknownSlot = rig.PlayClip(HeroClip, "Tail");
    ClipInSlotOptions beyond;
    beyond.startPosition = 100.0f;
    const Handle outside = rig.PlayClip(HeroClip, "Mouth", beyond);
    const Handle foreign = rig.PlayClip(OtherClip, "DefaultSlot");
    REQUIRE(!unknownSlot.IsNull() && !outside.IsNull() && !foreign.IsNull() && rig.Settle());
    CHECK(rig.recorder.seen.Size() == 3);
    CHECK(rig.recorder.Has(NotStarted(unknownSlot, Reason::InvalidOptions)));
    CHECK(rig.recorder.Has(NotStarted(outside, Reason::InvalidOptions)));
    CHECK(rig.recorder.Has(NotStarted(foreign, Reason::SkeletonMismatch)));

    // 이제 바로 알 수 있으므로 부른 자리에서 오류다.
    CHECK(rig.PlayClip(HeroClip, "Tail").IsNull() && rig.lastError == ErrorCode::NotFound);
    CHECK(rig.PlayClip(HeroClip, "Mouth", beyond).IsNull() &&
          rig.lastError == ErrorCode::InvalidArgument);
    CHECK(rig.PlayClip(OtherClip, "DefaultSlot").IsNull() &&
          rig.lastError == ErrorCode::TypeMismatch);
    // 클립이 아닌 에셋과, 컴포지션으로 재생하려는 클립이다.
    CHECK(rig.PlayClip(HeroMesh, "DefaultSlot").IsNull() &&
          rig.lastError == ErrorCode::TypeMismatch);
    CHECK(rig.Play(HeroClip).IsNull() && rig.lastError == ErrorCode::TypeMismatch);
    CHECK(rig.PlayClip(Unknown, "DefaultSlot").IsNull() && rig.lastError == ErrorCode::NotFound);
    CHECK(rig.recorder.seen.Size() == 3);
}

// 기다리는 동안의 그룹 규칙이다. 한 클립을 기다리는 재생도 슬롯마다 그룹이 다르다.
TEST(SkeletalMeshSlotClipLoad_GroupsWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle replaced = rig.PlayClip(HeroClip, "DefaultSlot");
    const Handle face = rig.PlayClip(HeroClip, "Mouth");
    const Handle newer = rig.PlayClip(HeroClip, "DefaultSlot");
    REQUIRE(!replaced.IsNull() && !face.IsNull() && !newer.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(replaced, Reason::Replaced), Change(face, Kind::Started),
                            Change(newer, Kind::Started)}));

    // 그룹을 모를 때 온 정지는 적어 두었다가 그 그룹의 재생만 끝낸다.
    LoadRig stopped;
    REQUIRE(stopped.ready && stopped.SpawnHero());
    const Handle body = stopped.PlayClip(HeroClip, "DefaultSlot");
    const Handle mouth = stopped.PlayClip(HeroClip, "Mouth");
    REQUIRE(!body.IsNull() && !mouth.IsNull());
    REQUIRE(stopped.With(stopped.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationCompositionsInGroup(stopped.N("Face")).IsOk();
    }));
    REQUIRE(stopped.Settle());
    CHECK(stopped.recorder.Are({Change(body, Kind::Started), NotStarted(mouth, Reason::Stopped)}));
}

// root motion이 있는 클립은 그룹이 다른 root motion 재생도 끊는다.
TEST(SkeletalMeshSlotClipLoad_RootMotion) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Slide) && rig.PreloadClip(MovingClip) &&
            rig.PreloadClip(HeroClip) && rig.Settle());
    const Handle slide = rig.Play(Slide);
    REQUIRE(!slide.IsNull() && !rig.PlayClip(HeroClip, "DefaultSlot").IsNull());
    CHECK(!rig.recorder.Has(Change(slide, Kind::BlendingOut, true)));
    REQUIRE(!rig.PlayClip(MovingClip, "DefaultSlot").IsNull());
    CHECK(rig.recorder.Has(Change(slide, Kind::BlendingOut, true)));
}

// 커브 덮어쓰기는 로드돼 있어야 한다. 블렌드 아웃의 커브도 재생할 때 사본을 만든다.
TEST(SkeletalMeshSlotClipLoad_CustomBlendCurve) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.PreloadClip(HeroClip) && rig.Settle());
    ClipInSlotOptions options;
    options.blendOut.easing = BlendEasing::Custom;
    options.blendOut.customCurve = FixedId(BlendCurve);
    CHECK(rig.PlayClip(HeroClip, "DefaultSlot", options).IsNull() &&
          rig.lastError == ErrorCode::NotReady);
    Handle handle;
    {
        AssetRequest request;
        request.id = FixedId(BlendCurve);
        request.expectedType = GeneratedType<FloatCurveAsset>::Id();
        auto ticket = rig.manager->RequestAsset(request);
        REQUIRE(ticket && rig.Settle());
        handle = rig.PlayClip(HeroClip, "DefaultSlot", options);
    }

    REQUIRE(!handle.IsNull() && rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(handle).IsOk();
    }));
    CHECK(rig.Status(handle)->blendEasing == BlendEasing::Custom);
}

// 할당에 실패하면 앞의 재생이 그대로이고 통지도 없다.
TEST(SkeletalMeshSlotClipLoad_PlayAllocationFailures) {
    enum class Source : uint8 {
        // 이 컴포넌트가 미리 로드했다.
        Preloaded,
        // Attack이 참조해 이미 메모리에 있다.
        Resident,
        // 새로 로드해야 한다.
        Missing
    };
    for (const Source from : {Source::Preloaded, Source::Resident, Source::Missing}) {
        const uint64 asset = from == Source::Missing ? MovingClip : HeroClip;
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) &&
                (from != Source::Preloaded || rig.PreloadClip(asset)) && rig.Settle());
        const Handle first = rig.Play(Attack);
        REQUIRE(!first.IsNull());
        rig.recorder.Clear();
        ClipInSlotOptions options;
        options.loopCount = 1.5f;
        uint32 failures = 0;
        Handle second;
        for (uint64 attempt = 1; second.IsNull(); ++attempt) {
            rig.failing.FailOnAttempt(attempt);
            second = rig.PlayClip(asset, "DefaultSlot", options);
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
        CHECK(rig.IsLoading(second) == (from == Source::Missing));
        REQUIRE(rig.Settle());
        CHECK(rig.recorder.Has(Change(second, Kind::Started)) &&
              rig.recorder.Has(Change(first, Kind::BlendingOut, true)));
    }
}

// 로드가 끝난 뒤 자료를 만들다가 할당에 실패하면 LoadFailed를 한 번만 낸다. 시작했으면 Started를
// 한 번만 낸다.
TEST(SkeletalMeshSlotClipLoad_LateAllocationFailures) {
    ClipInSlotOptions options;
    options.loopCount = 1.5f;
    uint32 failures = 0;
    bool injected = true;
    for (uint64 attempt = 1; injected; ++attempt) {
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero());
        const Handle handle = rig.PlayClip(HeroClip, "DefaultSlot", options);
        REQUIRE(!handle.IsNull() && rig.IsLoading(handle));
        rig.failing.FailOnAttempt(attempt);
        const bool settled = rig.Settle();
        injected = rig.failing.Attempts() >= attempt;
        rig.failing.DisableFailure();
        REQUIRE(settled);
        const bool started = rig.recorder.Are({Change(handle, Kind::Started)});
        CHECK(started || rig.recorder.Are({NotStarted(handle, Reason::LoadFailed)}));
        CHECK(rig.Status(handle).HasValue() == started);
        failures += started ? 0 : 1;
        // 실패한 뒤에도 다시 재생할 수 있다.
        const Handle again = rig.PlayClip(HeroClip, "Mouth", options);
        REQUIRE(!again.IsNull() && rig.Settle());
        CHECK(rig.recorder.Has(Change(again, Kind::Started)));
    }

    CHECK(failures >= 1);
}

// 한 클립을 기다리던 재생 가운데 하나가 시작하지 못한다고 알릴 때, 처리기가 나머지를 바꾼다.
TEST(SkeletalMeshSlotClipLoad_ChangesInsideNotStarted) {
    enum class Action : uint8 {
        StopAll,
        Replay,
        ChangeMesh,
        Destroy
    };
    for (const Action action :
         {Action::StopAll, Action::Replay, Action::ChangeMesh, Action::Destroy}) {
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero());
        const Handle unknownSlot = rig.PlayClip(HeroClip, "Tail");
        const Handle face = rig.PlayClip(HeroClip, "Mouth");
        REQUIRE(!unknownSlot.IsNull() && !face.IsNull());
        const auto clip = rig.Soft<AnimationClip>(HeroClip);
        const auto noMesh = rig.Soft<SkinnedAsset>(0);
        const Name mouth = rig.N("Mouth");
        Handle replayed;
        const auto act = [&](SkeletalMeshComponent& c) noexcept {
            switch (action) {
            case Action::StopAll:
                CHECK(c.StopAllAnimationCompositions().IsOk());
                break;
            case Action::Replay: {
                auto played = c.PlayClipInSlot(clip, mouth);
                REQUIRE(played);
                replayed = played.Value();
                break;
            }
            case Action::ChangeMesh:
                CHECK(c.SetSkinnedAsset(noMesh).IsOk());
                break;
            case Action::Destroy:
                CHECK(rig.world->DestroyComponent(rig.hero).IsOk());
                break;
            }
        };
        bool acted = false;
        REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.animationCompositionChanged
                .TryAddLambda([&c, &act, &acted,
                               unknownSlot](WeakObjectRef<SkeletalMeshComponent>,
                                            const AnimationCompositionChange& change) noexcept {
                    if (change.handle == unknownSlot && !acted) {
                        acted = true;
                        act(c);
                    }
                })
                .IsOk();
        }));
        REQUIRE(rig.Settle());
        CHECK(acted && rig.recorder.Has(NotStarted(unknownSlot, Reason::InvalidOptions)));
        if (action == Action::Destroy) {
            // 파괴한 컴포넌트는 다음 Tick에 등록을 해제한다.
            REQUIRE(rig.world->Tick(FrameSeconds));
        }

        // 핸들마다 마지막 통지가 한 번이거나, 재생하는 중이다.
        const usize finished = rig.recorder.Count(Kind::NotStarted) - 1;
        const usize ended = rig.recorder.Count(Kind::Ended);
        const usize started = rig.recorder.Count(Kind::Started);
        switch (action) {
        case Action::StopAll:
            CHECK(rig.recorder.Has(NotStarted(face, Reason::Stopped)) && started == 0);
            break;
        case Action::Replay:
            CHECK(rig.recorder.Has(Change(replayed, Kind::Started)) && !rig.IsLoading(replayed));
            CHECK(rig.Status(replayed) && finished + started == 2);
            break;
        case Action::ChangeMesh:
        case Action::Destroy:
            CHECK(finished == 1 && started == 0 && ended == 0);
            CHECK(rig.recorder.Has(NotStarted(face, Reason::ComponentReset)));
            break;
        }
    }
}

// 메시를 기다리는 동안 클립을 다시 넣으면 새 자료로 시작한다.
TEST(SkeletalMeshSlotClipLoad_ReloadWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.PreloadClip(HeroClip) && rig.Settle());
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    ClipInSlotOptions options;
    options.startPosition = 1.5f;
    const Handle kept = rig.PlayClip(HeroClip, "Mouth");
    const Handle outside = rig.PlayClip(HeroClip, "DefaultSlot", options);
    REQUIRE(rig.IsLoading(kept) && rig.IsLoading(outside));

    // 새 자료는 길이가 1초라, 1.5초에서 시작하는 재생은 설정이 잘못된 것이 된다.
    auto shorter = SharedPtr<AnimationSlotClipShared>::TryMake(rig.allocator, rig.allocator);
    AnimationCompositionClip clip = NewCompositionClip(rig.allocator);
    REQUIRE(shorter && clip.data);
    EditClip(clip).skeleton = FixedId(HeroSkeleton);
    EditClip(clip).playLength = 1.0f;
    REQUIRE(EditClip(clip).skeletonReference.TryPushBack(Transform::Identity()));
    AnimationSlotClipShared& data = *shorter.Value();
    data.skeleton = FixedId(HeroSkeleton);
    data.section = rig.N("Default");
    REQUIRE(data.clips.TryPushBack(Move(clip)) &&
            data.slots.TryPushBack({rig.N("DefaultSlot"), rig.N("DefaultGroup")}) &&
            data.slots.TryPushBack({rig.N("Mouth"), rig.N("Face")}));
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSlotClip(FixedId(HeroClip), shorter.Value()).IsOk();
    }));
    // 시작 위치는 메시가 와서 시작할 때 본다.
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsLoading(kept) && rig.IsLoading(outside));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are(
        {Change(kept, Kind::Started), NotStarted(outside, Reason::InvalidOptions)}));
    CHECK(rig.PlayClip(HeroClip, "DefaultSlot", options).IsNull() &&
          rig.lastError == ErrorCode::InvalidArgument);
}

// 클립과 컴포지션은 항목 32개를 함께 쓰고, 오래전에 쓴 것부터 서로 밀어낸다.
TEST(SkeletalMeshSlotClipLoad_SharedCapacity) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.PreloadClip(MovingClip));
    for (uint64 index = 0; index + 2 < FillerCount; ++index) {
        REQUIRE(rig.Preload(FirstFiller + index));
    }

    // 서른세 번째인 컴포지션이 가장 오래된 클립을 밀어낸다.
    REQUIRE(rig.Settle() && rig.Preload(FirstFiller + FillerCount - 2) && rig.Settle());
    // 클립을 다시 재생하면 그다음 오래된 컴포지션을 밀어낸다.
    const Handle clip = rig.PlayClip(MovingClip, "Mouth");
    REQUIRE(!clip.IsNull() && rig.IsLoading(clip) && rig.Settle());
    CHECK(rig.recorder.Has(Change(clip, Kind::Started)));
    const Handle kept = rig.Play(FirstFiller + 1);
    CHECK(!kept.IsNull() && !rig.IsLoading(kept));
    const Handle evicted = rig.Play(FirstFiller);
    CHECK(!evicted.IsNull() && rig.IsLoading(evicted));
}

} // namespace skeletal_mesh_slot_clip_load_tests_file
} // namespace rocks::test
