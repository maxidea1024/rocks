#pragma once

#include "../../Gameplay/Tests/CharacterMovementTestSupport.h"
#include "../../WorldIntegration/Tests/RootMotionRig.h"
#include "WarpNoticeRecorder.h"

#include <Animation/RootMotionMode.generated.h>
#include <Core/Move.h>
#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarpingWorld/MotionWarpingWorldModule.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>

#include <Base/InitializerList.h>

// 캐릭터를 목표에 맞추는 시험이 함께 쓰는 엔진이다(Docs/Design/MotionWarping 4.7절). 메시는
// 캡슐의 발밑에 붙어 −90도 돌아 있고, 애니메이션의 앞은 메시의 +Y다.
namespace rocks::test::motion_warping_fixture {

namespace mesh_fixture = skinned_mesh_component_tests_file;
namespace movement = character_movement_test_support;

inline constexpr float CharacterWindowStart = 0.25f;
inline constexpr float CharacterWindowEnd = 0.75f;
inline constexpr float AnimationSpeed = 200.0f;
// 구간의 끝에서 멈추므로 구간이 끝난 프레임이 어디까지 가든 자리가 같다.
inline constexpr int FramesPastEnd = 50;
inline constexpr double CharacterTolerance = 2.0e-2;
inline constexpr double HighAbove = 5000.0;

// 메시 에셋을 만드는 데 드는 타입이다. 만든 사본은 다른 World에서도 쓴다.
struct MeshAssetTypes {
    MeshAssetTypes() noexcept
        : types(allocator), modules(types, allocator),
          isReady(RegisterMotionWarpingWorldTypes(modules).IsOk()) {
    }

    ~MeshAssetTypes() {
        CHECK(modules.Unregister());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool isReady;
};

struct WarpCharacter {
    ObjectHandle actor;
    ObjectHandle movement;
    ObjectHandle mesh;
    ObjectHandle warping;
};

struct WarpCharacterScene {
    explicit WarpCharacterScene(bool withPhysics) noexcept
        : assets(assetTypes), notices(assetTypes.allocator), fixture(withPhysics) {
        // 에셋의 이름을 World에서도 쓴다.
        fixture.config.sharedNames = &assets.names;
        fixture.config.registerModuleTypes = [](ModuleRegistration& modules) noexcept {
            return RegisterMotionWarpingWorldTypes(modules);
        };
        isReady = assetTypes.isReady && assets.ready && fixture.Start().IsOk();
    }

    // 캐릭터를 놓는다. 바닥에 세우면 at의 높이는 쓰지 않는다.
    bool Add(WarpCharacter& out, Vec3d at, bool onFloor) noexcept {
        at.z = onFloor ? movement::StandHeight : at.z;
        if (!isReady || !fixture.SpawnCharacter(at, out.actor, out.movement)) {
            return false;
        }

        World& world = Current();
        const auto mesh = world.AddComponent<SkeletalMeshComponent>(out.actor);
        const auto warping = world.AddComponent<MotionWarpingComponent>(out.actor);
        ObjectHandle root;
        (void)world.With<Actor>(out.actor,
                                [&](const Actor& actor) noexcept { root = actor.RootComponent(); });
        if (!mesh || !warping) {
            return false;
        }

        out.mesh = mesh.Value();
        out.warping = warping.Value();
        SoftObjectRef<SkinnedAsset> reference(assetTypes.allocator);
        auto shared = assets.ReadWithLods(assetTypes.allocator, 1, 0, mesh_fixture::SkeletonAsset);
        bool isSet = false;
        return shared && reference.TryAssign(mesh_fixture::HeroAsset, {}) &&
               WithMesh(out,
                        [&](SkeletalMeshComponent& c) noexcept {
                            isSet =
                                c.AttachTo(root).IsOk() &&
                                c.SetRelativeLocation(
                                     Vec3d(0.0, 0.0, -Character::DefaultCapsuleHalfHeight))
                                    .IsOk() &&
                                c.SetRelativeRotation(
                                     Rotator<double>(0.0, -90.0, 0.0).ToQuaternion())
                                    .IsOk() &&
                                c.SetSkinnedAsset(reference).IsOk() &&
                                c.ApplyLoadedSkinnedMesh(mesh_fixture::HeroAsset, shared).IsOk();
                        }) &&
               isSet;
    }

    World& Current() noexcept {
        return fixture.Current();
    }

    Name N(StringView text) noexcept {
        return assets.Intern(text);
    }

    template <class Call>
    bool WithMesh(const WarpCharacter& character, Call&& call) noexcept {
        return Current()
            .With<SkeletalMeshComponent>(character.mesh,
                                         [&](SkeletalMeshComponent& c) noexcept { call(c); })
            .IsOk();
    }

    template <class Call>
    bool Warping(const WarpCharacter& character, Call&& call) noexcept {
        return Current()
            .With<MotionWarpingComponent>(character.warping,
                                          [&](MotionWarpingComponent& c) noexcept { call(c); })
            .IsOk();
    }

    bool SetTarget(const WarpCharacter& character, const Vec3d& location, double yaw) noexcept {
        bool isSet = false;
        return Warping(character,
                       [&](MotionWarpingComponent& c) noexcept {
                           isSet = c.SetTargetTransform(N("Goal"), location,
                                                        Rotator<double>(0.0, yaw, 0.0))
                                       .IsOk();
                       }) &&
               isSet;
    }

    // 앞으로 가다가 구간의 끝에서 멈추는 1.5초짜리 컴포지션이다. settings는 "Goal" 구간이다.
    // settings를 고치려면 edit을 준다.
    template <class Edit>
    bool Play(const WarpCharacter& character, Edit&& edit) noexcept {
        constexpr float KeySeconds = 0.25f;
        constexpr uint32 KeyCount = 7;
        Allocator& allocator = assetTypes.allocator;
        auto made = SharedPtr<AnimationCompositionShared>::TryMake(allocator, allocator);
        SharedAnimationClip clip = composition_test::NewCompositionClip(allocator);
        if (!made || !clip.data) {
            return false;
        }

        const float length = KeySeconds * static_cast<float>(KeyCount - 1);
        AnimationClipData& data = composition_test::EditClip(clip);
        data.skeleton = mesh_fixture::SkeletonAsset;
        data.playLength = length;
        data.playback.sampleRate = FrameRate::TryCreate(4, 1).Value();
        data.playback.sampleCount = KeyCount;
        data.rootMotion.enable = true;
        ClipPlaybackTrack track(allocator);
        bool isFilled =
            data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View()).IsOk() &&
            track.rotation.TryPushBack(Quat::Identity()) && track.scale.TryPushBack(Vec3::One());
        for (uint32 key = 0; key < KeyCount; ++key) {
            const float seconds =
                math::Min(static_cast<float>(key) * KeySeconds, CharacterWindowEnd);
            isFilled = isFilled &&
                       track.translation.TryPushBack(Vec3(0.0f, AnimationSpeed * seconds, 0.0f));
        }

        AnimationCompositionShared& composition = *made.Value();
        composition.skeleton = mesh_fixture::SkeletonAsset;
        composition.slotGroup = N("Body");
        composition.length = length;
        composition.hasRootMotion = true;
        composition.hasEventSettings = true;
        AnimationCompositionSection section;
        section.name = N("Default");
        AnimationCompositionPlacedSegment segment;
        segment.clipEndTime = length;
        segment.length = length;
        AnimationCompositionTrack slot(allocator);
        slot.slot = N("DefaultSlot");
        slot.length = length;
        ClipEvent event;
        event.time = CharacterWindowStart;
        event.duration = CharacterWindowEnd - CharacterWindowStart;
        isFilled = isFilled && data.playback.trackToBone.TryPushBack(uint16{0}) &&
                   data.playback.tracks.TryPushBack(Move(track)) &&
                   event.settings.Emplace<MotionWarpEventSettings>(assetTypes.types, allocator);
        if (!isFilled) {
            return false;
        }

        MotionWarpEventSettings& settings = *event.settings.Get<MotionWarpEventSettings>();
        settings.target = N("Goal");
        edit(settings);
        SoftObjectRef<AnimationComposition> reference(allocator);
        constexpr AssetId CompositionAsset{Guid{0x57415250434f4d50ull, 1}};
        isFilled = composition.sections.TryPushBack(section) &&
                   slot.segments.TryPushBack(segment) &&
                   composition.clips.TryPushBack(Move(clip)) &&
                   composition.tracks.TryPushBack(Move(slot)) &&
                   composition.events.TryPushBack(Move(event)) &&
                   reference.TryAssign(CompositionAsset, {});
        bool isPlaying = false;
        return isFilled &&
               WithMesh(character,
                        [&](SkeletalMeshComponent& c) noexcept {
                            isPlaying =
                                c.ApplyLoadedAnimationComposition(CompositionAsset, made.Value())
                                    .IsOk() &&
                                c.PlayAnimationComposition(reference).IsOk();
                        }) &&
               isPlaying;
    }

    Vec3d Location(const WarpCharacter& character) noexcept {
        return movement::LocationOf(Current(), character.actor);
    }

    double Yaw(const WarpCharacter& character) noexcept {
        return movement::YawOf(Current(), character.actor);
    }

    MeshAssetTypes assetTypes;
    mesh_fixture::SkinnedAssets assets;
    WarpNoticeRecorder notices;
    // World가 위의 것을 쓰므로 먼저 사라져야 한다.
    movement::Fixture fixture;
    bool isReady = false;
};

} // namespace rocks::test::motion_warping_fixture
