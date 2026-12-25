#include "SlotLayerRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트의 root motion 시험이다(Docs/Design/AnimationComposition 8.3, 11.2절): 방식 네 가지,
// Everything의 가중, 이동이 먼저 진행한 시간, 이벤트의 순서, Character가 아닌 Actor.
namespace rocks::test {
namespace skeletal_mesh_root_motion_tests_file {

using namespace composition_component_fixture;
using Mode = RootMotionMode;
using Phase = ClipEventPhase;

// root가 +X로 움직이는 속도(cm/s)다.
constexpr float Speed = 100.0f;
constexpr float PlayedArm = 30.0f;
constexpr float Tolerance = 1.0e-3f;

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

// 옮겨질 때마다 메시의 시간을 진행해 달라고 하는 root다(겹침 처리기 자리).
class AskingRoot final : public SceneComponent {
    ROCKS_NATIVE_TYPE(AskingRoot, SceneComponent, 0x4b9d27e6a1c05f83ull, 0xd2683f1c7ae4b095ull)

public:
    explicit AskingRoot(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    SkeletalMeshComponent* mesh = nullptr;
    uint32 refused = 0;

protected:
    void OnTransformUpdated() noexcept override {
        if (mesh != nullptr) {
            CHECK(mesh->IsPlayingRootMotion());
            refused += mesh->AdvanceRootMotion(0.25) ? 0 : 1;
        }
    }
};

// root를 0에서 length초 동안 Speed로 움직이게 바꾼다.
bool MakeMoving(AnimationClipData& data, float length) noexcept {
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

// Actor의 root가 AskingRoot이고 메시는 거기에 붙어 있다.
struct AskingRig : MotionRig {
    AskingRig() noexcept {
        auto registered = RegisterNativeClass<AskingRoot>(fixture.types);
        if (!ready || !registered) {
            ready = false;
            return;
        }

        token = registered.Value();
        hasToken = true;
        ObjectHandle owner;
        ready = With([&](SkeletalMeshComponent& c) noexcept {
            owner = c.GetOwner();
            return true;
        });
        auto added = fixture.world->AddComponent<AskingRoot>(owner);
        ready = ready && added.IsOk();
        if (!ready) {
            return;
        }

        root = added.Value();
        const auto placed = fixture.world->With<Actor>(
            owner, [&](Actor& actor) noexcept { return actor.SetRootComponent(root); });
        ready = placed.IsOk() &&
                With([&](SkeletalMeshComponent& c) noexcept { return c.AttachTo(root).IsOk(); });
    }

    ~AskingRig() {
        fixture.world.Reset();
        if (hasToken) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    ObjectHandle root{};
    TypeRegistrationToken token{};
    bool hasToken = false;
};

struct ModeCase {
    Mode mode;
    bool plays;
    bool movesActor;
    bool locksRoot;
};

constexpr ModeCase ModeCases[] = {{Mode::None, false, false, false},
                                  {Mode::Discard, false, false, true},
                                  {Mode::Everything, true, true, true},
                                  {Mode::AnimationCompositionsOnly, true, true, true}};

// 방식마다 Actor를 움직이는지와 pose의 root를 고정하는지 본다. 본의 질의도 같다.
TEST(SkeletalMeshRootMotion_Modes) {
    for (const ModeCase& entry : ModeCases) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
        CHECK(!rig.IsPlayingRootMotion());
        rig.SetMode(entry.mode);
        REQUIRE(!rig.Play(Attack).IsNull());
        CHECK(rig.IsPlayingRootMotion() == entry.plays);
        // 0.5초 뒤에는 블렌드 인이 끝나 있다.
        REQUIRE(rig.Tick(0.5));
        CHECK(rig.IsActorAt(entry.movesActor ? Speed * 0.5f : 0.0f));
        const float root = entry.locksRoot ? 0.0f : Speed * 0.5f;
        CHECK(rig.IsPose(root, PlayedArm));
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            const uint16 bones[] = {Root};
            Transform3f transforms[1];
            return c.EvaluateAnimationBones(bones, transforms).IsOk() &&
                   Near(transforms[0].translation.x, root, Tolerance);
        }));
    }
}

// 블렌드 아웃을 시작하면 바로 멈춘다. 시간을 나눠도 거리가 같다. Everything은 가중만큼 움직인다.
TEST(SkeletalMeshRootMotion_Blending) {
    // 자동 블렌드 아웃은 끝나기 0.25초 전에 시작한다.
    constexpr float ActiveDistance = Speed * (CompositionLength - BlendTime);
    for (const uint32 pieces : {1u, 4u, 16u}) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()) && !rig.Play(Attack).IsNull());
        for (uint32 piece = 0; piece < pieces; ++piece) {
            REQUIRE(rig.Tick(static_cast<double>(CompositionLength) / static_cast<double>(pieces)));
        }

        CHECK(rig.IsActorAt(ActiveDistance) && !rig.IsPlayingRootMotion());
        REQUIRE(rig.Tick(0.5));
        CHECK(rig.IsActorAt(ActiveDistance));
    }

    // 블렌드 인의 절반이면 나머지는 움직이지 않은 것으로 채운다.
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    rig.SetMode(Mode::Everything);
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    float expected = Speed * static_cast<float>(HalfBlend) * 0.5f;
    CHECK(rig.IsActorAt(expected));
    // 블렌드 아웃 중에도 남은 가중만큼 움직인다: 1.75초까지 다 섞이고, 1.875초의 가중은 절반이다.
    REQUIRE(rig.Tick(1.625));
    expected += Speed * 1.625f;
    CHECK(rig.IsActorAt(expected));
    REQUIRE(rig.Tick(HalfBlend));
    expected += Speed * static_cast<float>(HalfBlend) * 0.5f;
    CHECK(rig.IsActorAt(expected));
}

// Everything에서 가지 레이어는 root 본을 덮는 만큼만 움직이고, 단일 클립은 덮이지 않은 만큼
// 움직인다.
TEST(SkeletalMeshRootMotion_LayerWeights) {
    struct LayerCase {
        StringView bone;
        // 컴포지션이 움직이는 비율이다. 나머지는 단일 클립이다.
        float share;
    };

    for (const LayerCase& entry : {LayerCase{"arm", 0.0f}, LayerCase{"root", 1.0f}}) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving("UpperBody")) &&
                rig.SetLayers({{"UpperBody", entry.bone}}));
        rig.SetMode(Mode::Everything);
        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
        CHECK(rig.IsActorAt(Speed * 0.5f * entry.share));
    }

    // 단일 클립은 혼자서도 움직이고 반복의 끝을 넘어 이어진다. 컴포지션과 속도가 같으면 블렌드
    // 중에도 온전히 그 속도다.
    MotionRig both;
    REQUIRE(both.ready && both.Apply(Attack, both.Moving()) && both.PlayMovingClip());
    both.SetMode(Mode::Everything);
    REQUIRE(both.Tick(0.25));
    CHECK(both.IsActorAt(Speed * 0.25f) && both.IsPose(0.0f, ReferenceArm));
    REQUIRE(both.Tick(1.0));
    CHECK(both.IsActorAt(Speed * 1.25f));
    REQUIRE(!both.Play(Attack).IsNull() && both.Tick(HalfBlend));
    CHECK(both.IsActorAt(Speed * 1.375f));

    // 움직임이 없는 컴포지션이 덮으면 단일 클립의 몫이 준다.
    MotionRig covered;
    REQUIRE(covered.ready && covered.PlayMovingClip() &&
            covered.Apply(Attack, covered.Pose("Body", "DefaultSlot", 0.0f, PlayedArm)));
    covered.SetMode(Mode::Everything);
    REQUIRE(!covered.Play(Attack).IsNull() && covered.Tick(HalfBlend));
    CHECK(covered.IsActorAt(Speed * static_cast<float>(HalfBlend) * 0.5f));
    REQUIRE(covered.Tick(0.5));
    CHECK(covered.IsActorAt(Speed * static_cast<float>(HalfBlend) * 0.5f));
}

// AnimationCompositionsOnly에서 단일 클립은 Actor를 움직이지 않지만 root는 고정한다.
TEST(SkeletalMeshRootMotion_SingleClipOnly) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.PlayMovingClip() && rig.Tick(0.5));
    CHECK(!rig.IsPlayingRootMotion() && rig.IsActorAt(0.0f) && rig.IsPose(0.0f, ReferenceArm));
    rig.SetMode(Mode::None);
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsActorAt(0.0f) && rig.IsPose(Speed * 0.5f, ReferenceArm));
}

// 이동이 시간을 진행한 프레임에는 Tick이 다시 진행하지 않고 pose와 이벤트만 한다.
TEST(SkeletalMeshRootMotion_AdvancedByMover) {
    MoverRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "early", 0.125f, 0.0f, false) &&
            rig.AddEvent(data, "combo", 0.125f, 0.0f, true) &&
            rig.AddEvent(data, "late", 0.375f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    const Seen early = Fired(handle, Phase::Triggered, rig.N("early"));
    const Seen late = Fired(handle, Phase::Triggered, rig.N("late"));
    const Seen combo = Fired(handle, Phase::Triggered, rig.N("combo"), true);

    // 즉시 이벤트만 진행하는 동안 나온다.
    CHECK(Near(rig.Advance(0.25), Speed * 0.25f, Tolerance));
    CHECK(rig.IsAt(handle, "A", 0.25f) && rig.IsReference());
    CHECK(rig.recorder.Has(combo) && !rig.recorder.Has(early));

    // 한 프레임에 다시 진행하면 앞에서 남은 이벤트가 먼저다.
    CHECK(Near(rig.Advance(0.25), Speed * 0.25f, Tolerance));
    CHECK(rig.IsAt(handle, "A", 0.5f));
    CHECK(rig.recorder.Has(early) && !rig.recorder.Has(late));

    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.5f) && rig.IsPose(0.0f, PlayedArm));
    CHECK(rig.recorder.IsBefore(early, late) && rig.IsActorAt(0.0f));

    // 이동이 진행하지 않은 프레임에는 Tick이 진행하고, 움직임은 다음 이동이 가져간다.
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsAt(handle, "A", 0.625f) && rig.IsActorAt(0.0f));
    CHECK(Near(rig.Advance(0.125), Speed * 0.25f, Tolerance));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsAt(handle, "A", 0.75f));

    // 두 번 이어서 스스로 진행하면 마지막 것만 남는다.
    REQUIRE(rig.Tick(0.0625) && rig.Tick(0.0625));
    CHECK(Near(rig.Advance(0.0625), Speed * 0.125f, Tolerance));
    CHECK(rig.IsActorAt(0.0f));
}

// 이동이 진행하다 재생이 끝나도 남은 이벤트와 통지는 그 프레임의 Tick이 낸다.
TEST(SkeletalMeshRootMotion_EndsWhileAdvancing) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(Near(rig.Advance(CompositionLength), Speed * (CompositionLength - BlendTime), Tolerance));
    CHECK(!rig.recorder.Has(Change(handle, Kind::Ended)) && !rig.IsPlayingRootMotion());
    // 재생 중이 아니면 진행하지 않는다.
    CHECK(rig.Advance(0.25) < 0.0f);
    REQUIRE(rig.Tick(CompositionLength));
    CHECK(rig.recorder.Has(Change(handle, Kind::Ended)) && rig.recorder.Has(AllEnded()));
    CHECK(rig.IsReference());
}

// 이벤트 처리기 안에서는 진행하지 않는다. 처리기가 재생을 멈추면 움직임도 거기까지다.
TEST(SkeletalMeshRootMotion_InsideHandler) {
    MoverRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "combo", 0.25f, 0.0f, true) &&
            rig.AddEvent(data, "hit", 0.125f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    uint32 refused = 0;
    bool stops = false;
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                // 재생 중인데도 거절해야 이 검사가 막은 것이다.
                CHECK(target->IsPlayingRootMotion());
                refused += target->AdvanceRootMotion(0.25) ? 0 : 1;
                if (stops && event.immediate) {
                    CHECK(target->StopAnimationComposition(event.composition).IsOk());
                }
            })
            .IsOk();
    }));
    CHECK(Near(rig.Advance(0.5), Speed * 0.5f, Tolerance));
    REQUIRE(rig.Tick(0.5));
    CHECK(refused == 2 && rig.IsAt(handle, "A", 0.5f));

    // 다시 즉시 이벤트를 지나며 멈춘다. 0.25초에서 멈추므로 뒤의 움직임은 없다.
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPosition(handle, 0.1875f, false).IsOk();
    }));
    stops = true;
    CHECK(Near(rig.Advance(0.25), Speed * 0.0625f, Tolerance));
    CHECK(refused == 3 && !rig.IsPlayingRootMotion());
}

// 보이지 않아 pose를 계산하지 않는 설정이어도 Actor는 움직인다.
TEST(SkeletalMeshRootMotion_Hidden) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    rig.fixture.world->SetDedicatedServer(true);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::OnlyTickPoseWhenRendered);
        return true;
    }));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(0.5));
    CHECK(rig.IsActorAt(Speed * 0.5f) && rig.IsAt(handle, "A", 0.5f) && rig.IsReference());
    // 블렌드 아웃 중에는 Actor를 움직이지 않지만 끝까지 진행한다.
    REQUIRE(rig.Tick(1.375));
    CHECK(!rig.IsPlayingRootMotion() && !rig.recorder.Has(Change(handle, Kind::Ended)));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.recorder.Has(Change(handle, Kind::Ended)) && rig.recorder.Has(AllEnded()));
    CHECK(rig.IsActorAt(Speed * (CompositionLength - BlendTime)));
}

// 시간을 진행하지 않는 컴포넌트와 멈춘 재생은 움직이지 않는다.
TEST(SkeletalMeshRootMotion_Paused) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    const auto pause = [&](bool paused) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(paused);
            return true;
        });
    };
    REQUIRE(pause(true) && rig.Tick(0.25));
    CHECK(!rig.IsPlayingRootMotion() && rig.IsActorAt(0.0f));
    REQUIRE(pause(false) && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPaused(handle, true).IsOk();
    }));
    // 멈춘 재생도 재생 중이지만 움직임이 없다.
    CHECK(rig.IsPlayingRootMotion() && rig.Advance(0.25) < 0.0f);
    // 첫 Tick은 앞의 진행을 이어받고, 둘째 Tick은 스스로 진행한다.
    REQUIRE(rig.Tick(0.25) && rig.Tick(0.25));
    CHECK(rig.IsActorAt(0.0f) && rig.IsAt(handle, "A", 0.0f));
}

// 메시가 돌아가 있으면 그 방향으로 움직이고, 옮길 수 없는 root는 그대로다.
TEST(SkeletalMeshRootMotion_MovesRoot) {
    constexpr double QuarterTurn = 90.0;
    for (const ComponentMobility mobility :
         {ComponentMobility::Movable, ComponentMobility::Static}) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            const bool turned =
                c.SetRelativeRotation(Rotator<double>(0.0, QuarterTurn, 0.0).ToQuaternion()).IsOk();
            c.SetMobility(mobility);
            return turned;
        }));
        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.25) && rig.Tick(0.25));
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            const double expected =
                mobility == ComponentMobility::Movable ? static_cast<double>(Speed) * 0.5 : 0.0;
            return Near(static_cast<float>(c.WorldLocation().x), 0.0f, Tolerance) &&
                   Near(static_cast<float>(c.WorldLocation().y), static_cast<float>(expected),
                        Tolerance);
        }));
    }
}

// Actor 하나에 메시가 둘이면 목록에서 앞의 것만 움직인다.
TEST(SkeletalMeshRootMotion_FirstComponentMoves) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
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
            !rig.Play(Attack).IsNull());
    rig.component = first;
    REQUIRE(!rig.Play(Attack).IsNull());
    const auto tickBoth = [&]() noexcept {
        rig.component = added.Value();
        const bool ticked = rig.Tick(0.25);
        rig.component = first;
        return ticked && rig.Tick(0.25);
    };
    REQUIRE(tickBoth());
    CHECK(rig.IsActorAt(Speed * 0.25f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return true;
    }));
    REQUIRE(tickBoth());
    CHECK(rig.IsActorAt(Speed * 0.5f));
}

// 이동이 시간을 진행한 뒤에 leader를 따르게 되어도 남은 이벤트와 통지는 그 프레임의 Tick이 낸다.
TEST(SkeletalMeshRootMotion_LeaderAfterAdvance) {
    for (const bool insideHandler : {false, true}) {
        MoverRig rig;
        REQUIRE(rig.ready);
        const ObjectHandle follower = rig.component;
        const ObjectHandle leader = rig.fixture.AddMesh();
        REQUIRE(!leader.IsNull());
        rig.component = leader;
        REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
        rig.component = follower;
        const MutableComposition data = rig.Moving();
        REQUIRE(data && rig.AddEvent(data, "combo", 0.125f, 0.0f, true) &&
                rig.AddEvent(data, "hit", 0.25f, 0.0f, false) && rig.Apply(Attack, data));
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull());
        SkeletalMeshComponent* target = nullptr;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            target = &c;
            return c.clipEvent
                .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                                  const SkeletalMeshClipEvent& event) noexcept {
                    if (insideHandler && event.immediate) {
                        CHECK(target->SetLeaderPoseComponent(leader).IsOk());
                    }
                })
                .IsOk();
        }));
        (void)rig.Advance(0.5);
        const Seen hit = Fired(handle, Phase::Triggered, rig.N("hit"));
        CHECK(!rig.recorder.Has(hit));
        if (!insideHandler) {
            REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(leader).IsOk();
            }));
        }

        REQUIRE(rig.Tick(0.5));
        CHECK(rig.recorder.Has(hit) && !rig.IsPlayingRootMotion());
        CHECK(rig.IsAt(handle, "A", 0.5f));

        // leader를 떼면 다음 Tick부터 다시 진행한다.
        REQUIRE(rig.With(
            [](SkeletalMeshComponent& c) noexcept { return c.SetLeaderPoseComponent({}).IsOk(); }));
        REQUIRE(rig.Tick(0.25));
        CHECK(rig.IsAt(handle, "A", 0.75f));
    }
}

// Tick 없이 다시 진행할 때도 단일 클립의 처리기가 멈춘 컴포지션의 통지는 그 차례에 나온다.
TEST(SkeletalMeshRootMotion_OrderWhenAdvancedAgain) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.PlayMovingClip(true, true));
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "hit", 0.125f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.phase == Phase::Triggered && event.composition.IsNull()) {
                    (void)target->StopAnimationComposition(handle);
                }
            })
            .IsOk();
    }));
    // 단일 클립은 0.3초의 step과 0.5초에 시작하는 swing을 지난다. step의 처리기가 재생을 멈춘다.
    CHECK(rig.Advance(0.6) > 0.0f);
    (void)rig.Advance(0.0625);
    const Seen swing = Fired({}, Phase::Began, rig.N("swing"));
    CHECK(rig.recorder.IsBefore(swing, Fired(handle, Phase::Triggered, rig.N("hit"))));
    CHECK(rig.recorder.IsBefore(swing, Change(handle, Kind::BlendingOut, true)));
}

// 이동이 시간을 진행한 뒤에 애니메이션을 꺼도 지나온 구간의 이벤트는 그 프레임의 Tick이 낸다.
TEST(SkeletalMeshRootMotion_DisabledAfterAdvance) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.PlayMovingClip(true, true));
    const MutableComposition data = rig.Moving();
    REQUIRE(data && rig.AddEvent(data, "hit", 0.125f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    // 단일 클립은 0.3초의 step을 지난다.
    CHECK(rig.Advance(0.375) > 0.0f);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(false);
        return true;
    }));
    const Seen step = Fired({}, Phase::Triggered, rig.N("step"));
    CHECK(!rig.recorder.Has(step));
    REQUIRE(rig.Tick(0.375));
    CHECK(rig.recorder.IsBefore(step, Fired(handle, Phase::Triggered, rig.N("hit"))));

    // 꺼진 동안에는 시간이 흐르지 않아 0.5초의 swing이 시작하지 않는다.
    REQUIRE(rig.Tick(0.375));
    CHECK(!rig.recorder.Has(Fired({}, Phase::Began, rig.N("swing"))));
    CHECK(rig.IsAt(handle, "A", 0.375f));
}

// Actor를 옮기는 동안 불린 처리기는 시간을 다시 진행하지 못한다.
TEST(SkeletalMeshRootMotion_AskedWhileMoving) {
    AskingRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    SkeletalMeshComponent* mesh = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        mesh = &c;
        return true;
    }));
    const auto ask = [&](SkeletalMeshComponent* target) noexcept {
        uint32 refused = 0;
        CHECK(rig.fixture.world
                  ->With<AskingRoot>(rig.root,
                                     [&](AskingRoot& value) noexcept {
                                         value.mesh = target;
                                         refused = value.refused;
                                     })
                  .IsOk());
        return refused;
    };
    (void)ask(mesh);
    REQUIRE(rig.Tick(0.5));
    CHECK(ask(nullptr) > 0);
    CHECK(rig.IsAt(handle, "A", 0.5f) && rig.IsActorAt(Speed * 0.5f));
}

// 컴포지션의 시간이 할당 실패로 흐르지 않은 프레임에도 단일 클립의 몫은 움직인다.
TEST(SkeletalMeshRootMotion_AllocationFailures) {
    constexpr uint64 MaxAttempts = 256;
    bool finished = false;
    uint32 stalled = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        MotionRig rig;
        REQUIRE(rig.ready && rig.PlayMovingClip() && rig.Apply(Attack, rig.Moving()) &&
                rig.Apply(Wave, rig.Pose("Arms", "UpperBody", 0.0f, PlayedArm)));
        rig.SetMode(Mode::Everything);
        // 재생이 둘이면 첫 Tick이 통지의 자리를 늘린다.
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull() && !rig.Play(Wave).IsNull());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(HalfBlend);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        const float moved = Speed * static_cast<float>(HalfBlend);
        if (rig.IsAt(handle, "A", 0.0f)) {
            ++stalled;
            CHECK(rig.IsActorAt(moved));
        } else {
            // 할당에 실패한 재생은 그 프레임의 움직임을 버린다(6.8절). 단일 클립의 몫은 남을 수
            // 있다.
            const float x = rig.ActorX();
            CHECK(rig.IsActorAt(moved) || (!finished && x >= 0.0f && x < moved));
        }

        const float before = rig.ActorX();
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsActorAt(before + moved));
    }

    CHECK(finished && stalled > 0);
}

// 컴포넌트가 이동보다 먼저 Tick한 프레임에는 이동이 시간을 다시 진행하지 않고 그 움직임을 쓴다.
TEST(SkeletalMeshRootMotion_TickedBeforeMover) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    // 다음 Tick이 World의 지금 프레임이 되게 한다.
    rig.frame = rig.fixture.world->LastStep().frameIndex - 1;
    REQUIRE(rig.Tick(0.25));
    CHECK(Near(rig.Advance(0.25), Speed * 0.25f, Tolerance));
    CHECK(rig.IsAt(handle, "A", 0.25f) && rig.Advance(0.25) < 0.0f);
    CHECK(rig.IsAt(handle, "A", 0.25f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsAt(handle, "A", 0.5f));
    CHECK(Near(rig.Advance(0.25), Speed * 0.5f, Tolerance));
    CHECK(rig.IsAt(handle, "A", 0.75f));
}

// 끝에 머문 단일 클립은 움직임이 없다. 앞선 메시가 Actor를 움직이는 동안의 움직임은 남기지 않는다.
TEST(SkeletalMeshRootMotion_NothingLeft) {
    MoverRig rig;
    REQUIRE(rig.ready && rig.PlayMovingClip(false));
    rig.SetMode(Mode::Everything);
    CHECK(Near(rig.Advance(1.5), Speed, Tolerance));
    CHECK(rig.IsPlayingRootMotion() && rig.Advance(0.25) < 0.0f);

    MoverRig two;
    REQUIRE(two.ready && two.Apply(Attack, two.Moving()));
    const ObjectHandle first = two.component;
    ObjectHandle owner;
    REQUIRE(two.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    auto added = two.fixture.world->AddComponent<SkeletalMeshComponent>(owner);
    REQUIRE(added && !two.Play(Attack).IsNull());
    two.component = added.Value();
    REQUIRE(two.SetMesh(HeroAsset) && two.ApplyMesh(HeroAsset) && two.Apply(Attack, two.Moving()) &&
            !two.Play(Attack).IsNull());
    REQUIRE(two.Tick(0.25));
    two.component = first;
    REQUIRE(two.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return true;
    }));
    two.component = added.Value();
    CHECK(Near(two.Advance(0.25), Speed * 0.25f, Tolerance));
}

// 준비가 끝난 뒤에는 움직임을 섞을 때 할당하지 않는다.
TEST(SkeletalMeshRootMotion_Allocations) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.PlayMovingClip() && rig.Apply(Attack, rig.Moving()));
    rig.SetMode(Mode::Everything);
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    const uint64 before = rig.fixture.worldAllocator.Attempts();
    REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    CHECK(rig.fixture.worldAllocator.Attempts() == before);
}

// 서버가 위치를 정하는 Actor는 이쪽 root motion이 옮기지 않는다(게임 네트워킹 6.33절). 애니메이션은
// 그대로 돌고, 뽑은 양은 남지 않아 놓은 뒤에 한꺼번에 움직이지 않는다.
TEST(SkeletalMeshRootMotion_ServerMovedActorStaysPut) {
    MotionRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Moving()));
    ObjectHandle owner;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    World& world = *rig.fixture.world;
    REQUIRE(world.MarkActorReceived(owner) && world.SetActorMovedByServer(owner, true));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPlayingRootMotion() && rig.IsActorAt(0.0f) && rig.IsPose(0.0f, PlayedArm));
    REQUIRE(world.SetActorMovedByServer(owner, false));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsActorAt(Speed * 0.25f));
}

} // namespace skeletal_mesh_root_motion_tests_file
} // namespace rocks::test
