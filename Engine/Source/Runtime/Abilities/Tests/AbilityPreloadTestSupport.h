#pragma once

#include "AbilityActiveTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Object/SoftObjectRef.h>

// 쿠킹한 효과 에셋을 읽는 시험의 환경이다(Docs/Design/Abilities 3.4절).
namespace rocks::ability_test {

// 효과를 쿠킹 패키지로 낸 AssetManager와, 그것으로 에셋을 읽는 World다. 읽기는 Settle이 끝낸다.
struct PreloadScene {
    static constexpr uint64 CookedContextHigh = 0x4142494c434f4f4bull; // "ABILCOOK"

    // outer와 extra는 AbilityScene의 것이다.
    explicit PreloadScene(OuterSubsystemLookup outer = {},
                          Span<const WorldSubsystemType> extra = {}) noexcept
        : world(WorldKind::Game, true, outer, false, extra),
          assets(&world.dictionary, PackageKind::Cooked, &world.names),
          cooked(assets.env, CookedContextHigh) {
        if (!world.Ready()) {
            platform::Fatal("Test world could not be made");
        }
    }

    // World가 AssetManager보다 먼저 끝난다.
    ~PreloadScene() {
        EndWorld();
    }

    void EndWorld() noexcept {
        world.End();
    }

    // 지금까지 만든 효과를 쿠킹하고 World가 읽을 곳으로 정한다.
    void Publish() noexcept {
        for (usize index = 0; index < assets.packages.Size(); ++index) {
            auto package =
                assets.assets.TryPin<Package>(assets.access, assets.packages[index].Handle());
            if (!package ||
                !cooked.Add(Move(package.Value()), EffectScene::FirstPackage + index + 1)) {
                platform::Fatal("Test package could not be cooked");
            }
        }

        if (!cooked.Publish() || !Subsystem().BindManager(*cooked.manager)) {
            platform::Fatal("Test cooked assets could not be published");
        }
    }

    void Settle() noexcept {
        if (!cooked.Settle()) {
            platform::Fatal("Test assets could not be loaded");
        }
    }

    // 읽기를 시작한 채로 멈춰 둔다. 다음 Settle이 끝낸다.
    void BeginReading() noexcept {
        cooked.io.hold = true;
        if (!cooked.manager->Pump()) {
            platform::Fatal("Test assets could not be requested");
        }
    }

    AbilityWorldSubsystem& Subsystem() noexcept {
        return *world.world->GetSubsystem<AbilityWorldSubsystem>();
    }

    // order번째로 만든(1부터) 패키지의 id다.
    static AssetId Id(uint64 order) noexcept {
        return asset_test::FixedId(EffectScene::FirstPackage + order);
    }

    SoftObjectRef<AbilityEffect> Ref(AssetId asset, StringView path = {}) noexcept {
        SoftObjectRef<AbilityEffect> ref(world.system);
        if (!ref.TryAssign(asset, path)) {
            platform::Fatal("Test asset reference could not be made");
        }

        return ref;
    }

    AbilityTemplateLease Preload(ObjectHandle component, AssetId asset) noexcept {
        auto lease = world.Abilities(component).Preload(Ref(asset));
        if (!lease) {
            platform::Fatal("Test effect could not be requested");
        }

        return Move(lease.Value());
    }

    // 최대 체력을 value만큼 더하는 새 효과다.
    ObjectHandle AddMaxHealth(float value, EffectDurationPolicy policy) noexcept {
        const ObjectHandle effect = assets.Effect();
        (void)assets.Modifier(effect, "maxHealth", AttributeOp::Add, assets.Leveled(effect, value));
        assets.Edit(effect).durationPolicy = policy;
        return effect;
    }

    AbilityScene world;
    EffectScene assets;
    test::ai_cooked::AiCookedScene cooked;
    VitalKeys keys;
};

} // namespace rocks::ability_test
