#pragma once

#include "SlotLayerRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <Core/Move.h>

// 컴포넌트의 root motion 시험이 함께 쓰는 준비 코드다(Docs/Design/AnimationComposition 8.3, 8.6절).
namespace rocks::test::root_motion_fixture {

using namespace composition_component_fixture;
using Mode = RootMotionMode;

// root가 +X로 움직이는 속도(cm/s)다.
inline constexpr float Speed = 100.0f;
inline constexpr float PlayedArm = 30.0f;
inline constexpr float Tolerance = 1.0e-3f;

// 움직임을 직접 가져가는 Actor다(이동 컴포넌트가 있는 Character 자리).
class MoverActor final : public Actor {
    ROCKS_NATIVE_TYPE(MoverActor, Actor, 0x7c25e1f09ab84d36ull, 0x8f41d6b7203c95eaull)

public:
    explicit MoverActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool ConsumesRootMotion() const noexcept override {
        return true;
    }
};

// root를 0에서 length초 동안 Speed로 움직이게 바꾼다.
inline bool MakeMoving(AnimationClipData& data, float length) noexcept {
    data.playback.sampleRate = FrameRate::TryCreate(1, static_cast<uint32>(length)).Value();
    data.playback.sampleCount = 2;
    data.rootMotion.enable = true;
    Array<Vec3>& keys = data.playback.tracks[Root].translation;
    keys.Clear();
    return keys.TryPushBack(Vec3::Zero()) && keys.TryPushBack(Vec3(Speed * length, 0.0f, 0.0f));
}

struct MotionRig : SlotRig {
    MotionRig() noexcept {
        ready = ready && MakeRoot();
    }

    // 메시를 그 Actor의 root로 둔다.
    bool MakeRoot() noexcept {
        ObjectHandle owner;
        return With([&](SkeletalMeshComponent& c) noexcept {
                   owner = c.GetOwner();
                   return true;
               }) &&
               fixture.world
                   ->With<Actor>(
                       owner,
                       [&](Actor& actor) noexcept { return actor.SetRootComponent(component); })
                   .IsOk();
    }

    // 2초 동안 root가 Speed로 움직이는 컴포지션이다.
    MutableComposition Moving(StringView slot = "DefaultSlot") noexcept {
        MutableComposition made = Pose("Body", slot, 0.0f, PlayedArm);
        if (!made || !MakeMoving(EditClip(made->clips[0]), CompositionLength)) {
            return {};
        }

        made->hasRootMotion = true;
        return made;
    }

    // 1초 동안 root가 Speed로 움직이는 단일 클립을 재생한다. 이벤트는 0.3초의 step과
    // 0.5–0.7초의 swing이다.
    bool PlayMovingClip(bool loops = true, bool withEvents = false) noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"),
                                                   withEvents ? N("step") : Name{},
                                                   withEvents ? N("swing") : Name{});
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        if (!clip || !reference.TryAssign(ClipAsset, {})) {
            return false;
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다. arm 트랙은 첫 값 하나만 남긴다.
        AnimationClipShared& data = const_cast<AnimationClipShared&>(*clip);
        Array<Vec3>& arm = data.playback.tracks[Arm].translation;
        arm.Clear();
        return arm.TryPushBack(Vec3(ReferenceArm, 0.0f, 0.0f)) && MakeMoving(data, 1.0f) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, loops).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    void SetMode(Mode mode) noexcept {
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            c.SetRootMotionMode(mode);
            return true;
        });
    }

    bool IsPlayingRootMotion() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept { return c.IsPlayingRootMotion(); });
    }

    // 이동 쪽처럼 시간을 진행한다. 움직임이 없으면 -1이다.
    float Advance(double delta) noexcept {
        float moved = -1.0f;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            if (const Optional<Transform3f> motion = c.AdvanceRootMotion(delta); motion) {
                moved = motion->translation.x;
            }

            return true;
        });
        return moved;
    }

    float ActorX() noexcept {
        double x = 0.0;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            x = c.WorldLocation().x;
            return true;
        });
        return static_cast<float>(x);
    }

    bool IsActorAt(float x) noexcept {
        return Near(ActorX(), x, Tolerance);
    }
};

// 메시의 Actor가 움직임을 직접 가져간다.
struct MoverRig : MotionRig {
    MoverRig() noexcept {
        auto registered = RegisterNativeClass<MoverActor>(fixture.types);
        if (!ready || !registered) {
            ready = false;
            return;
        }

        token = registered.Value();
        hasToken = true;
        auto spawned = fixture.world->SpawnActor<MoverActor>(SpawnParams{});
        ready = spawned.IsOk();
        if (!ready) {
            return;
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
        ready = added.IsOk();
        if (!ready) {
            return;
        }

        component = added.Value();
        ready = SetMesh(HeroAsset) && ApplyMesh(HeroAsset) && MakeRoot() &&
                With([&](SkeletalMeshComponent& c) noexcept { return recorder.Attach(c); });
    }

    ~MoverRig() {
        fixture.world.Reset();
        if (hasToken) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    TypeRegistrationToken token{};
    bool hasToken = false;
};

} // namespace rocks::test::root_motion_fixture
