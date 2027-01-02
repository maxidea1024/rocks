#pragma once

#include "../../InputActions/Tests/InputAssetScene.h"

#include <Core/Memory/UniquePtr.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 월드의 진동 시험이 쓰는 World다(Docs/Design/InputActions 10.8절). 플레이어 없이 한 자리의 모터
// 값을 바로 읽는다. 에셋은 시험이 Settle을 부를 때만 준비된다.
namespace rocks::haptic_test {

inline constexpr double FrameSeconds = 0.25;
inline constexpr uint64 EffectNumber = 1;
inline constexpr uint64 AttenuationNumber = 2;
inline constexpr uint64 BadAttenuationNumber = 3;
inline constexpr uint64 MissingNumber = 99;
inline constexpr float EffectSeconds = 1.0f;
inline constexpr float AssetLevel = 0.5f;

// 모든 모터가 seconds 동안 level인 효과다.
inline bool FillEffect(input::HapticEffect& effect, uint64 number, float level,
                       float seconds) noexcept {
    Allocator& allocator = effect.channels.GetAllocator();
    input::HapticChannel channel(allocator);
    effect.id = Guid{0x48415054, number};
    return channel.curve.TryAddKey(0.0f, level) && channel.curve.TryAddKey(seconds, level) &&
           effect.channels.TryPushBack(Move(channel));
}

// 시험의 에셋 셋을 만든다. level은 효과의 세기다.
inline bool AddAssets(input_asset_test::InputAssetScene& scene, float level) noexcept {
    auto* const effect = asset_test::Pointer<input::HapticEffectAsset>(
        scene.Source(), scene.AddAsset<input::HapticEffectAsset>(EffectNumber));
    auto* const attenuation = asset_test::Pointer<input::HapticAttenuation>(
        scene.Source(), scene.AddAsset<input::HapticAttenuation>(AttenuationNumber));
    auto* const bad = asset_test::Pointer<input::HapticAttenuation>(
        scene.Source(), scene.AddAsset<input::HapticAttenuation>(BadAttenuationNumber));
    if (effect == nullptr || attenuation == nullptr || bad == nullptr) {
        return false;
    }

    attenuation->attenuation.shapeExtents = Vec3(100.0f, 0.0f, 0.0f);
    attenuation->attenuation.falloffDistance = 1000.0f;
    bad->attenuation.falloffDistance = -1.0f;
    const bool filled = FillEffect(effect->effect, 0, level, EffectSeconds);
    // 대표 에셋의 id는 AssetId다.
    effect->effect.id = Guid{};
    return filled;
}

struct HapticWorld {
    explicit HapticWorld(WorldKind kind = WorldKind::Game, bool refreshable = false) noexcept
        : scene(env) {
        scene.refreshable = refreshable;
        ready = scene.Ready() && RegisterGameplayTypes(env.modules) &&
                AddAssets(scene, AssetLevel) && scene.Start() && StartWorld(kind);
    }

    ~HapticWorld() {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (scene.manager) {
            CHECK(scene.manager->Shutdown());
        }
    }

    HapticWorld(const HapticWorld&) = delete;
    HapticWorld& operator=(const HapticWorld&) = delete;

    bool StartWorld(WorldKind kind) noexcept {
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type(),
                                                 GameplayWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "Haptic";
        desc.kind = kind;
        desc.context = {0x484150544943ull, 1};
        desc.timeStep = {FrameSeconds, 1.0, 8};
        desc.objects.names = &env.names;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, env.types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        return world->Initialize() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*scene.manager) &&
               (kind == WorldKind::Editor || world->BeginPlay());
    }

    WorldHapticPlayer& Player() noexcept {
        return world->GetSubsystem<GameplayWorldSubsystem>()->WorldHaptics();
    }

    bool Tick(double seconds = FrameSeconds) noexcept {
        return world->Tick(seconds).IsOk();
    }

    // 에셋 로드를 끝낸다.
    bool Settle() noexcept {
        for (uint32 round = 0; round < 64; ++round) {
            scene.worker.RunAll();
            if (!scene.manager->Pump()) {
                return false;
            }

            if (!world->GetSubsystem<ComponentAssetLoader>()->HasPendingAssets()) {
                return true;
            }
        }

        return false;
    }

    // x에 멈춰 있는(autoActivate 끔) 한 번짜리 진동을 만든다. 시작까지 마친다.
    ObjectHandle Add(double x = 0.0) noexcept {
        const auto actor = world->SpawnActor<Actor>();
        const auto added = actor ? world->AddComponent<HapticComponent>(actor.Value())
                                 : Result<ObjectHandle>::Failure(actor.Error());
        const ObjectHandle component = added ? added.Value() : ObjectHandle{};
        Change(component, [x](HapticComponent& haptic) noexcept {
            haptic.autoActivate = false;
            haptic.looping = false;
            CHECK(haptic.SetRelativeLocation(Vec3d(x, 0.0, 0.0)));
        });
        return component;
    }

    // level을 seconds 동안 내는 코드 효과를 넣는다.
    void SetEffect(ObjectHandle component, float level, float seconds, uint64 number = 7) noexcept {
        input::HapticEffect effect(allocator);
        REQUIRE(FillEffect(effect, number, level, seconds));
        Change(component,
               [&](HapticComponent& haptic) noexcept { CHECK(haptic.SetEffect(effect)); });
    }

    template <class Body>
    void Change(ObjectHandle component, Body&& body) noexcept {
        CHECK(world->With<HapticComponent>(component, body));
    }

    ErrorCode Play(ObjectHandle component, float startTime = 0.0f) noexcept {
        ErrorCode error = ErrorCode::NotFound;
        Change(component, [&](HapticComponent& haptic) noexcept {
            const auto played = haptic.Play(startTime);
            error = played ? ErrorCode::None : played.Error();
        });
        return error;
    }

    bool IsPlaying(ObjectHandle component) noexcept {
        bool playing = false;
        Change(component,
               [&](const HapticComponent& haptic) noexcept { playing = haptic.IsPlaying(); });
        return playing;
    }

    void CountFinished(ObjectHandle component, uint32& count) noexcept {
        Change(component, [&count](HapticComponent& haptic) noexcept {
            CHECK(haptic.playbackFinished.TryAddLambda([&count]() noexcept { ++count; }));
        });
    }

    // x에서 느끼는 왼쪽 큰 모터의 값이다.
    float At(double x) noexcept {
        return Player().Accumulate(*world, Vec3d(x, 0.0, 0.0)).leftLarge;
    }

    bool AssignEffect(ObjectHandle component, uint64 number) noexcept {
        SoftObjectRef<input::HapticEffectAsset> reference(allocator);
        bool assigned = number == 0 || reference.TryAssign(asset_test::FixedId(number), {}).IsOk();
        Change(component, [&](HapticComponent& haptic) noexcept {
            assigned = assigned && haptic.SetEffectAsset(reference).IsOk();
        });
        return assigned;
    }

    bool AssignAttenuation(ObjectHandle component, uint64 number) noexcept {
        SoftObjectRef<input::HapticAttenuation> reference(allocator);
        bool assigned = number == 0 || reference.TryAssign(asset_test::FixedId(number), {}).IsOk();
        Change(component, [&](HapticComponent& haptic) noexcept {
            assigned = assigned && haptic.SetAttenuationAsset(reference).IsOk();
        });
        return assigned;
    }

    SystemAllocator allocator;
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace rocks::haptic_test
