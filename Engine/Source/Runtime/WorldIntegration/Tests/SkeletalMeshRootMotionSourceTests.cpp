#include "RootMotionRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionBoneScratch.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <AnimationRuntime/RootMotionAccumulator.h>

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

// 목록이 내놓은 움직임과 맞는지다. 움직임이 없으면 비어 있고, 있으면 순서대로 이어 붙인 값이다.
bool MatchesMotion(const SkeletalMeshComponent& mesh,
                   const Optional<Transform3f>& motion) noexcept {
    const auto sources = mesh.RootMotionSources();
    if (!motion) {
        return sources.IsEmpty();
    }

    RootMotionAccumulator sum;
    for (const AnimationCompositionRootMotionSource& source : sources) {
        sum.Accumulate(source.motion);
    }

    const Vec3 at = sum.Transform().translation;
    const float turn = Dot(sum.Transform().rotation, motion->rotation);
    return !sources.IsEmpty() && Near(at.x, motion->translation.x, Tolerance) &&
           Near(at.y, motion->translation.y, Tolerance) &&
           Near(at.z, motion->translation.z, Tolerance) && Near(math::Abs(turn), 1.0f, Tolerance);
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

// 번호는 목록을 내놓을 때마다 바뀐다. 스스로 진행한 움직임은 가져갈 때까지 기다리는 중이다.
TEST(SkeletalMeshRootMotionSources_Serial) {
    struct Counts {
        uint64 serial = 0;
        bool isPending = false;
    };

    const auto read = [](MotionRig& rig) noexcept {
        Counts counts;
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            counts.serial = c.RootMotionSourcesSerial();
            counts.isPending = c.HasPendingRootMotion();
            return true;
        }));
        return counts;
    };
    MotionRig own;
    REQUIRE(own.ready && own.Apply(Attack, own.Moving()) && own.Tick(0.25));
    const Counts idle = read(own);
    REQUIRE(!own.Play(Attack).IsNull() && own.Tick(0.25));
    const Counts first = read(own);
    CHECK(first.serial != idle.serial && !first.isPending);
    // 움직임이 없는 Tick은 목록을 비울 뿐이다.
    REQUIRE(own.Tick(0.0));
    CHECK(read(own).serial == first.serial);
    REQUIRE(own.Tick(0.25));
    CHECK(read(own).serial != first.serial);

    MoverRig mover;
    REQUIRE(mover.ready && mover.Apply(Attack, mover.Moving()) && !mover.Play(Attack).IsNull());
    const Counts before = read(mover);
    CHECK(!before.isPending);
    REQUIRE(mover.Tick(0.25));
    CHECK(read(mover).serial == before.serial && read(mover).isPending);
    REQUIRE(mover.Advance(0.25) > 0.0f);
    const Counts taken = read(mover);
    CHECK(taken.serial != before.serial && !taken.isPending);
    // 앞선 진행을 이어받는 Tick은 새로 진행하지 않는다.
    REQUIRE(mover.Tick(0.25));
    CHECK(read(mover).serial == taken.serial && !read(mover).isPending);
}

// 고정 tick으로 도는 예측처럼 컴포넌트의 Tick 없이 잇달아 진행하면 마지막 진행의 것만 있다. 앞
// 진행의 이벤트 처리기가 재생을 멈추면 움직임도 목록도 없다.
TEST(SkeletalMeshRootMotionSources_BackToBack) {
    MoverRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "stop", 0.625f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        SkeletalMeshComponent* target = &c;
        return c.clipEvent
            .TryAddLambda([target](WeakObjectRef<SkeletalMeshComponent>,
                                   const SkeletalMeshClipEvent& event) noexcept {
                CHECK(target->StopAnimationComposition(event.composition).IsOk());
            })
            .IsOk();
    }));
    for (const float begin : {0.0f, 0.25f, 0.5f}) {
        CHECK(Near(rig.Advance(0.25), Speed * 0.25f, Tolerance));
        const SeenSources seen = ReadSources(rig);
        REQUIRE(seen.count == 1);
        CHECK(IsEntry(seen.entries[0], handle, begin, begin + 0.25f));
    }

    CHECK(rig.Advance(0.25) < 0.0f && ReadSources(rig).count == 0);
}

// 갖고 있는 동안 재생을 멈추면 보이지 않다가, 다음 재생의 움직임과 함께 나온다.
TEST(SkeletalMeshRootMotionSources_KeptAcrossStop) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle first = rig.Play(Attack);
    REQUIRE(!first.IsNull() && rig.Tick(0.25));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(first).IsOk();
    }));
    CHECK(rig.Advance(0.25) < 0.0f && ReadSources(rig).count == 0);
    const Handle second = rig.Play(Attack);
    REQUIRE(!second.IsNull());
    CHECK(Near(rig.Advance(0.25), Speed * 0.5f, Tolerance));
    const SeenSources seen = ReadSources(rig);
    REQUIRE(seen.count == 2);
    CHECK(IsEntry(seen.entries[0], first, 0.0f, 0.25f));
    CHECK(IsEntry(seen.entries[1], second, 0.0f, 0.25f));
}

// 도는 root motion에서도 항목을 순서대로 이어 붙이면 내놓은 움직임이다.
TEST(SkeletalMeshRootMotionSources_Turning) {
    MoverRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Moving();
    REQUIRE(data);
    Array<Quat>& keys = EditClip(data->clips[0]).playback.tracks[Root].rotation;
    keys.Clear();
    REQUIRE(keys.TryPushBack(Quat::Identity()) &&
            keys.TryPushBack(Quat::FromUnitAxisAngle(Vec3::Up(), math::Pi<float> / 2.0f)) &&
            rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        const Optional<Transform3f> motion = c.AdvanceRootMotion(0.75);
        return motion && c.RootMotionSources().Size() == 2 && motion->rotation.z > 0.1f &&
               MatchesMotion(c, motion);
    }));
}

// 즉시 이벤트의 처리기가 상태를 바꿔도 목록은 내놓은 움직임과 맞는다.
TEST(SkeletalMeshRootMotionSources_HandlerChanges) {
    enum class Change : uint8 {
        Stop,
        Restart,
        Mode,
        Mesh,
        Leader
    };
    for (const Change change :
         {Change::Stop, Change::Restart, Change::Mode, Change::Mesh, Change::Leader}) {
        MoverRig rig;
        REQUIRE(rig.ready);
        const ObjectHandle leader = rig.fixture.AddMesh();
        const MutableComposition data = rig.Moving();
        REQUIRE(!leader.IsNull() && data && rig.AddEvent(data, "combo", 0.25f, 0.0f, true) &&
                rig.Apply(Attack, data) && !rig.Play(Attack).IsNull());
        uint32 calls = 0;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            SkeletalMeshComponent* target = &c;
            return c.clipEvent
                .TryAddLambda([&, target](WeakObjectRef<SkeletalMeshComponent>,
                                          const SkeletalMeshClipEvent& event) noexcept {
                    if (++calls > 1) {
                        return;
                    }

                    switch (change) {
                    case Change::Stop:
                        CHECK(target->StopAnimationComposition(event.composition).IsOk());
                        break;
                    case Change::Restart:
                        CHECK(!rig.Play(Attack).IsNull());
                        break;
                    case Change::Mode:
                        target->SetRootMotionMode(Mode::None);
                        break;
                    case Change::Mesh:
                        target->ClearLoadedSkinnedMesh();
                        break;
                    case Change::Leader:
                        CHECK(target->SetLeaderPoseComponent(leader).IsOk());
                        break;
                    }
                })
                .IsOk();
        }));
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            return MatchesMotion(c, c.AdvanceRootMotion(0.5));
        }));
        CHECK(calls >= 1);
        // 다음 진행도 맞는다.
        REQUIRE(rig.Tick(0.5));
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            return MatchesMotion(c, c.AdvanceRootMotion(0.125));
        }));
    }
}

// Everything에서는 root를 덮지 않는 레이어의 재생도 목록에 있다. 움직임은 단일 클립의 것뿐이다.
// 단일 클립이 없으면 내놓은 움직임이 없으므로 목록도 비어 있다.
TEST(SkeletalMeshRootMotionSources_NoShare) {
    for (const bool hasClip : {true, false}) {
        MotionRig rig;
        REQUIRE(rig.ready && (!hasClip || rig.PlayMovingClip()) &&
                rig.Apply(Attack, rig.Moving("UpperBody")) &&
                rig.SetLayers({{"UpperBody", "arm"}}));
        rig.SetMode(Mode::Everything);
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull() && rig.Tick(0.5));
        CHECK(rig.IsActorAt(hasClip ? Speed * 0.5f : 0.0f));
        const SeenSources seen = ReadSources(rig);
        REQUIRE(seen.count == (hasClip ? 1u : 0u));
        CHECK(!hasClip || IsEntry(seen.entries[0], handle, 0.0f, 0.5f));
    }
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
            // 컴포넌트의 메모리는 아직 회수되지 않았고 끝난 재생이 자료를 쥐고 있다. 목록과 등록한
            // 컴포지션은 놓았다.
            CHECK(data.UseCount() == playing - 1);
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

// 목록의 자료로 구한 한 순간의 본 변환은, 재생을 그 위치에 두고 root를 고정하지 않은 자세와
// 같다(8.7절).
TEST(SkeletalMeshRootMotionSources_BoneTransform) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    rig.SetMode(Mode::AnimationCompositionsOnly);
    REQUIRE(!rig.Play(Attack).IsNull());
    AnimationCompositionBoneScratch scratch(rig.fixture.allocator);
    // 첫 진행 뒤에는 블렌드 인이 끝나 있다.
    constexpr double Step = 0.5;
    for (const float position : {0.5f, 1.0f, 1.5f}) {
        rig.SetMode(Mode::AnimationCompositionsOnly);
        REQUIRE(rig.Tick(Step));
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            const auto sources = c.RootMotionSources();
            const SkinnedMeshShared* mesh = c.LoadedSkinnedMesh();
            if (sources.Size() != 1 || mesh == nullptr) {
                return false;
            }

            const auto data = sources[0].data;
            const auto binding = sources[0].binding;
            c.SetRootMotionMode(Mode::None);
            const uint16 bones[] = {Root, Arm};
            Transform3f played[2];
            if (!c.EvaluateAnimationBones(bones, played) ||
                !Near(played[0].translation.x, position * Speed, Tolerance)) {
                return false;
            }

            for (usize index = 0; index < 2; ++index) {
                const auto found = ExtractAnimationCompositionBoneTransform(
                    mesh->bones, *data, *binding, position, false, bones[index], scratch);
                if (!found ||
                    !Near(found.Value().translation.x, played[index].translation.x, Tolerance) ||
                    !Near(found.Value().translation.y, played[index].translation.y, Tolerance) ||
                    !Near(found.Value().translation.z, played[index].translation.z, Tolerance)) {
                    return false;
                }
            }

            return true;
        }));
    }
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

// 갖고 있던 움직임에 더하는 진행에서 할당이 실패하면 이번 항목만 빠지고, 목록은 움직임과 맞는다.
// 섹션 A(1초)를 여러 바퀴 돌아 범위의 버퍼를 늘려야 하는 진행이다.
TEST(SkeletalMeshRootMotionSources_KeptAllocationFailures) {
    constexpr uint64 MaxAttempts = 256;
    constexpr double ManyLoops = 6.0;
    bool finished = false;
    uint32 dropped = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        MoverRig rig;
        REQUIRE(rig.ready);
        const MutableComposition data = rig.Moving();
        REQUIRE(data);
        data->sections[0].nextSection = rig.N("A");
        REQUIRE(rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() && rig.Tick(0.25));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool matches = rig.With([](SkeletalMeshComponent& c) noexcept {
            return MatchesMotion(c, c.AdvanceRootMotion(ManyLoops));
        });
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        CHECK(matches);
        const usize count = ReadSources(rig).count;
        CHECK(count == 1 || count == 2);
        dropped += count == 1 ? 1 : 0;
    }

    CHECK(finished && dropped > 0);
}

} // namespace skeletal_mesh_root_motion_source_tests_file
} // namespace rocks::test
