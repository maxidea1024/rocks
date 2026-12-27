#include "RootMotionRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>

#include <Base/InitializerList.h>

// 컴포넌트가 내놓은 움직임이 나온 재생의 시험이다(Docs/Design/AnimationComposition 8.6, 11.2절):
// 목록이 보이는 때와 비는 때, 갖고 있던 움직임, 처리기, 수명.
namespace rocks::test {
namespace skeletal_mesh_root_motion_source_tests_file {

using namespace root_motion_fixture;

// 항목 하나의 요약이다. 목록보다 오래 두고 견준다.
struct SeenSource {
    Handle handle;
    float begin = 0.0f;
    float end = 0.0f;
    float motion = 0.0f;
    bool isActive = false;
};

struct SeenSources {
    static constexpr usize Limit = 4;

    SeenSource entries[Limit];
    usize count = 0;
};

// 지금 보이는 목록을 읽는다. 항목마다 범위에서 다시 뽑은 값이 motion과 같은지도 본다.
SeenSources ReadSources(const SkeletalMeshComponent& mesh) noexcept {
    SeenSources seen;
    for (const AnimationCompositionRootMotionSource& source : mesh.RootMotionSources()) {
        CHECK(!source.ranges.IsEmpty() && seen.count < SeenSources::Limit);
        if (source.ranges.IsEmpty() || seen.count == SeenSources::Limit) {
            break;
        }

        const Transform3f again =
            ExtractAnimationCompositionRootMotion(*source.data, *source.binding, source.ranges);
        CHECK(Near(again.translation.x, source.motion.translation.x, Tolerance));
        SeenSource& entry = seen.entries[seen.count++];
        entry.handle = source.handle;
        entry.begin = source.ranges[0].begin;
        entry.end = source.ranges[source.ranges.Size() - 1].end;
        entry.motion = source.motion.translation.x;
        entry.isActive = source.isActive;
    }

    return seen;
}

SeenSources ReadSources(Rig& rig) noexcept {
    SeenSources seen;
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        seen = ReadSources(c);
        return true;
    }));
    return seen;
}

bool IsEntry(const SeenSource& entry, Handle handle, float begin, float end) noexcept {
    return entry.handle == handle && entry.begin == begin && entry.end == end &&
           Near(entry.motion, (end - begin) * Speed, Tolerance);
}

// 스스로 옮기는 메시는 옮기는 데 쓴 움직임의 재생을 보인다. 움직임을 쓰지 않는 방식이면 비어 있다.
TEST(SkeletalMeshRootMotionSources_Modes) {
    for (const Mode mode :
         {Mode::None, Mode::Discard, Mode::Everything, Mode::AnimationCompositionsOnly}) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.PlayMovingClip() && rig.Apply(Attack, rig.Moving()));
        rig.SetMode(mode);
        // 단일 클립의 움직임에는 항목이 없다.
        REQUIRE(rig.Tick(0.25));
        CHECK(ReadSources(rig).count == 0);
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull() && rig.Tick(0.5));
        const bool offers = mode == Mode::Everything || mode == Mode::AnimationCompositionsOnly;
        const SeenSources seen = ReadSources(rig);
        REQUIRE(seen.count == (offers ? 1u : 0u));
        if (offers) {
            CHECK(IsEntry(seen.entries[0], handle, 0.0f, 0.5f) && seen.entries[0].isActive);
        }

        // 움직임이 없는 Tick은 목록을 비운다.
        REQUIRE(rig.Tick(0.0));
        CHECK(ReadSources(rig).count == 0);
    }
}

// 이동이 가져가는 움직임이다. 갖고 있던 움직임과 함께 주면 같은 재생이 진행한 순서로 두 번 나온다.
TEST(SkeletalMeshRootMotionSources_Mover) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(Near(rig.Advance(0.5), Speed * 0.5f, Tolerance));
    SeenSources seen = ReadSources(rig);
    REQUIRE(seen.count == 1);
    CHECK(IsEntry(seen.entries[0], handle, 0.0f, 0.5f));

    // 앞선 진행을 이어받는 Tick은 목록을 바꾸지 않는다.
    REQUIRE(rig.Tick(0.5));
    CHECK(ReadSources(rig).count == 1);
    // 스스로 진행한 움직임은 이동이 가져갈 때까지 보이지 않는다.
    REQUIRE(rig.Tick(0.125));
    CHECK(ReadSources(rig).count == 0);
    CHECK(Near(rig.Advance(0.25), Speed * 0.375f, Tolerance));
    seen = ReadSources(rig);
    REQUIRE(seen.count == 2);
    CHECK(IsEntry(seen.entries[0], handle, 0.5f, 0.625f));
    CHECK(IsEntry(seen.entries[1], handle, 0.625f, 0.875f));

    // 이어서 두 번 스스로 진행하면 마지막 것만 남는다.
    REQUIRE(rig.Tick(0.25) && rig.Tick(0.125) && rig.Tick(0.125));
    CHECK(Near(rig.Advance(0.125), Speed * 0.25f, Tolerance));
    seen = ReadSources(rig);
    REQUIRE(seen.count == 2);
    CHECK(IsEntry(seen.entries[0], handle, 1.0f, 1.125f));
    CHECK(IsEntry(seen.entries[1], handle, 1.125f, 1.25f));

    // 이번 진행에 움직임이 없어도 갖고 있던 것은 나온다.
    REQUIRE(rig.Tick(0.125) && rig.Tick(0.125));
    CHECK(Near(rig.Advance(0.0), Speed * 0.125f, Tolerance));
    seen = ReadSources(rig);
    REQUIRE(seen.count == 1);
    CHECK(IsEntry(seen.entries[0], handle, 1.25f, 1.375f));
}

// 컴포넌트가 이동보다 먼저 Tick한 프레임에는 그 Tick의 재생이다. 다시 부르면 비어 있다.
TEST(SkeletalMeshRootMotionSources_TickedBeforeMover) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    rig.frame = rig.fixture.world->LastStep().frameIndex - 1;
    REQUIRE(rig.Tick(0.25));
    CHECK(ReadSources(rig).count == 0);
    CHECK(Near(rig.Advance(0.5), Speed * 0.25f, Tolerance));
    const SeenSources seen = ReadSources(rig);
    REQUIRE(seen.count == 1);
    CHECK(IsEntry(seen.entries[0], handle, 0.0f, 0.25f));
    CHECK(rig.Advance(0.5) < 0.0f && ReadSources(rig).count == 0);
}

// 진행하는 동안에는 비어 있고, 그 뒤의 처리기는 볼 수 있다. 처리기 안이라 거절한 진행과, 재생을
// 멈추거나 새로 시작하는 일은 목록을 바꾸지 않는다.
TEST(SkeletalMeshRootMotionSources_Handlers) {
    MoverRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "combo", 0.25f, 0.0f, true) &&
            rig.AddEvent(data, "hit", 0.375f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    usize during = SeenSources::Limit;
    usize after = 0;
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.immediate) {
                    during = target->RootMotionSources().Size();
                    return;
                }

                // 재생 중일 때도, 멈춘 뒤에도 거절한다.
                CHECK(!target->AdvanceRootMotion(0.25));
                CHECK(target->StopAnimationComposition(event.composition).IsOk());
                CHECK(!target->AdvanceRootMotion(0.25));
                after = target->RootMotionSources().Size();
            })
            .IsOk();
    }));
    CHECK(Near(rig.Advance(0.5), Speed * 0.5f, Tolerance));
    CHECK(during == 0);
    REQUIRE(rig.Tick(0.5));
    CHECK(after == 1 && !rig.IsPlayingRootMotion());
    REQUIRE(!rig.Play(Attack).IsNull());
    const SeenSources seen = ReadSources(rig);
    REQUIRE(seen.count == 1);
    CHECK(IsEntry(seen.entries[0], handle, 0.0f, 0.5f) && seen.entries[0].isActive);
}

// 한 진행 도중에 블렌드 아웃을 시작하면 그때까지의 범위와 거짓인 isActive다. 끝난 재생의 자료도
// 다음 진행까지 남는다.
TEST(SkeletalMeshRootMotionSources_EndedPlay) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(rig.Advance(CompositionLength) > 0.0f);
    REQUIRE(rig.Tick(CompositionLength));
    CHECK(!rig.Status(handle));
    const SeenSources seen = ReadSources(rig);
    REQUIRE(seen.count == 1);
    CHECK(IsEntry(seen.entries[0], handle, 0.0f, CompositionLength - BlendTime));
    CHECK(!seen.entries[0].isActive);
    // 재생 중이 아니면 움직임도 목록도 없다.
    CHECK(rig.Advance(0.25) < 0.0f && ReadSources(rig).count == 0);
}

// leader를 따르는 Tick과 컴포넌트의 파괴는 쥐고 있던 재생 자료를 놓는다.
TEST(SkeletalMeshRootMotionSources_Released) {
    for (const bool destroys : {false, true}) {
        MoverRig rig;
        REQUIRE(rig.ready);
        const ObjectHandle leader = rig.fixture.AddMesh();
        REQUIRE(!leader.IsNull());
        const MutableComposition data = rig.Moving();
        const Handle handle = rig.Apply(Attack, data) ? rig.Play(Attack) : Handle{};
        REQUIRE(!handle.IsNull());
        const uint64 playing = data.UseCount();
        CHECK(rig.Advance(0.25) > 0.0f);
        CHECK(data.UseCount() == playing + 1);
        if (destroys) {
            REQUIRE(rig.fixture.world->DestroyComponent(rig.component));
            REQUIRE(rig.fixture.world->Tick(0.0));
            CHECK(data.UseCount() == 1);
            continue;
        }

        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(leader).IsOk();
        }));
        CHECK(ReadSources(rig).count == 1);
        REQUIRE(rig.Tick(0.25));
        CHECK(ReadSources(rig).count == 0 && data.UseCount() == playing);
    }
}

// 앞선 메시가 Actor를 움직이면 이 메시의 움직임은 버리므로 목록도 비어 있다.
TEST(SkeletalMeshRootMotionSources_NotTheMover) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()) && !rig.Play(Attack).IsNull());
    const ObjectHandle first = rig.component;
    ObjectHandle owner;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(owner);
    REQUIRE(added);
    rig.component = added.Value();
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) && rig.Apply(Attack, rig.Moving()) &&
            !rig.Play(Attack).IsNull() && rig.Tick(0.25));
    CHECK(ReadSources(rig).count == 0);
    rig.component = first;
    REQUIRE(rig.Tick(0.25));
    CHECK(ReadSources(rig).count == 1);
}

// AnimationCompositionsOnly에서 어느 할당이 실패해도 Actor가 움직인 거리는 목록의 합과 같다.
TEST(SkeletalMeshRootMotionSources_AllocationFailures) {
    constexpr uint64 MaxAttempts = 256;
    bool finished = false;
    uint32 dropped = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(0.25);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        const SeenSources seen = ReadSources(rig);
        CHECK(rig.IsActorAt(seen.count == 1 ? seen.entries[0].motion : 0.0f));
        dropped += seen.count == 0 ? 1 : 0;
        REQUIRE(rig.Tick(0.25));
        CHECK(ReadSources(rig).count == 1);
    }

    CHECK(finished && dropped > 0);
}

} // namespace skeletal_mesh_root_motion_source_tests_file
} // namespace rocks::test
