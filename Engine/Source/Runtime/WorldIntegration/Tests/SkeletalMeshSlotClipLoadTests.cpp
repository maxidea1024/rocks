#include "AnimationCompositionLoadTestSupport.h"

#include <Core/Move.h>

#include <Base/InitializerList.h>

// 로드를 기다리는 클립 재생의 시험이다(Docs/Design/AnimationComposition 6.10, 11.2절).
namespace rocks::test {
namespace skeletal_mesh_slot_clip_load_tests_file {

using namespace composition_load_fixture;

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
    for (const bool resident : {true, false}) {
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) &&
                (!resident || rig.PreloadClip(HeroClip)) && rig.Settle());
        const Handle first = rig.Play(Attack);
        REQUIRE(!first.IsNull());
        rig.recorder.Clear();
        ClipInSlotOptions options;
        options.loopCount = 1.5f;
        uint32 failures = 0;
        Handle second;
        for (uint64 attempt = 1; second.IsNull(); ++attempt) {
            rig.failing.FailOnAttempt(attempt);
            second = rig.PlayClip(HeroClip, "DefaultSlot", options);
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

} // namespace skeletal_mesh_slot_clip_load_tests_file
} // namespace rocks::test
