#pragma once

#include "SmartObjectWorldTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>
#include <EngineAssets/ComponentAssetSlots.h>

// 정의 에셋을 로드하는 컴포넌트 시험의 공용 환경이다(Docs/Design/SmartObject 4.9·7.3절).
namespace rocks::smart_object_test {

inline constexpr uint64 CookedContextHigh = 0x534d4f434f4f4bull; // "SMOCOOK"

// 자리가 slots개인 정의의 다른 판이다. 자리가 없으면 실행 사본을 만들지 못한다. AssetSeatScene보다
// 오래 살아야 한다. refreshable이면 다른 판으로 다시 저장할 수 있다.
struct SeatVersion {
    explicit SeatVersion(uint32 slots, bool refreshable = false) noexcept
        : definitions(PackageKind::Cooked), cooked(definitions.env, CookedContextHigh) {
        cooked.refreshable = refreshable;
        ready = definitions.Ready() &&
                definitions.Add(definitions.definition, &SmartObjectDefinition::defaultBehaviors,
                                definitions.Behavior<TestSlotBehavior>(1));
        for (uint32 slot = 1; slot <= slots; ++slot) {
            ready = ready && !definitions.Slot(slot).IsNull();
        }

        auto package =
            definitions.registry.TryPin<Package>(definitions.access, definitions.package.Handle());
        ready = ready && package &&
                cooked.Add(Move(package.Value()), DefinitionScene::DefinitionId) &&
                cooked.Publish();
    }

    DefinitionScene definitions;
    test::ai_cooked::AiCookedScene cooked;
    bool ready = false;
};

// 쿠킹한 정의 에셋 하나와 그것을 로드하는 게임 World다.
struct AssetSeatScene {
    // 엔진이 끝난 뒤에 결합을 푼다.
    struct NativeTagBinding {
        ~NativeTagBinding() {
            tags::UnbindNativeTags(dictionary);
        }

        const tags::TagDictionary& dictionary;
    };

    // 로드 중에 끝난 요청의 통지 함수는 엔진보다 오래 사는 AssetManager가 쥔다. 그래서 엔진
    // 메모리도 에셋 쪽 allocator에서 받는다.
    AssetSeatScene() noexcept
        : definitions(PackageKind::Cooked), binding{definitions.tags.dictionary},
          cooked(definitions.env, CookedContextHigh), world(&definitions.env.allocator) {
    }

    virtual ~AssetSeatScene() = default;

    // 정의를 쿠킹하기 전에 할 일이다.
    virtual bool PrepareDefinition() noexcept {
        return true;
    }

    bool Open() noexcept {
        behavior = definitions.Behavior<TestSlotBehavior>(1);
        if (!definitions.Ready() || definitions.Slot(1).IsNull() ||
            !definitions.Add(definitions.definition, &SmartObjectDefinition::defaultBehaviors,
                             behavior) ||
            !PrepareDefinition() || !tags::BindNativeTags(definitions.tags.dictionary).bound) {
            return false;
        }

        auto package =
            definitions.registry.TryPin<Package>(definitions.access, definitions.package.Handle());
        if (!package || !cooked.Add(Move(package.Value()), DefinitionScene::DefinitionId) ||
            !cooked.Publish()) {
            return false;
        }

        world.subsystems[1] = SmartObjectSubsystem::Type();
        world.config.sharedTags = &definitions.tags.dictionary;
        return world.Start(*cooked.manager).IsOk();
    }

    // 정의 id를 가리키는 컴포넌트가 있는 Actor를 만든다. 실패하면 빈 값이다.
    ObjectHandle Seat(uint64 id, ObjectHandle& component) noexcept {
        World& current = world.Current();
        auto actor = current.SpawnActorDeferred<Actor>();
        if (!actor) {
            return {};
        }

        auto added = current.AddComponent<SmartObjectComponent>(actor.Value());
        if (!added) {
            return {};
        }

        component = added.Value();
        const auto set = current.With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept {
                SoftObjectRef<SmartObjectDefinition> asset(world.allocator);
                return asset.TryAssign(asset_test::FixedId(id), StringView()).IsOk() &&
                       value.SetDefinitionAsset(asset).IsOk();
            });
        return set && set.Value() && current.FinishSpawning(actor.Value()) ? actor.Value()
                                                                           : ObjectHandle{};
    }

    // component로 bool 함수를 부른다. 컴포넌트가 없으면 거짓이다.
    template <class Action>
    bool On(ObjectHandle component, Action&& action) noexcept {
        auto result = world.Current().With<SmartObjectComponent>(component, action);
        return result && result.Value();
    }

    bool Pending(ObjectHandle component) noexcept {
        return On(component,
                  [](SmartObjectComponent& value) noexcept { return value.IsLoadPending(); });
    }

    SmartObjectHandle ObjectOf(ObjectHandle component) noexcept {
        SmartObjectHandle object;
        (void)On(component, [&](SmartObjectComponent& value) noexcept {
            object = value.SmartObject();
            return true;
        });
        return object;
    }

    SharedPtr<const SmartObjectTemplate> DefinitionOf(ObjectHandle component) noexcept {
        SharedPtr<const SmartObjectTemplate> definition;
        (void)On(component, [&](SmartObjectComponent& value) noexcept {
            definition = value.Definition();
            return true;
        });
        return definition;
    }

    // component가 등록한 객체의 자리 수다. 등록하지 않았으면 0이다.
    usize SlotCountOf(ObjectHandle component) noexcept {
        const auto definition = Objects().Definition(ObjectOf(component));
        return definition ? definition->Slots().Size() : 0;
    }

    bool Register(ObjectHandle component) noexcept {
        return On(component, [&](SmartObjectComponent& value) noexcept {
            return Objects().Register(value).IsOk();
        });
    }

    bool Unregister(ObjectHandle component) noexcept {
        return On(component, [&](SmartObjectComponent& value) noexcept {
            return Objects().Unregister(value).IsOk();
        });
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world.Current().GetSubsystem<SmartObjectSubsystem>();
    }

    // 정의를 version의 내용으로 다시 저장하고 새 판의 로드를 끝낸다. cooked.refreshable이어야 한다.
    bool Refresh(const SeatVersion& version) noexcept {
        if (!version.ready || !cooked.Save(version.cooked, DefinitionScene::DefinitionId)) {
            return false;
        }

        world.Loader()->RequestChangedAssets();
        return world.Loader()->Stats().refreshing != 0 && Settle() &&
               world.Loader()->Stats().refreshing == 0;
    }

    // component가 쥔 정의 에셋 객체다. 판마다 다르다.
    ObjectHandle Held(ObjectHandle component) noexcept {
        const AssetLease* const lease =
            world.Loader()->FindLease(component, ComponentSmartObjectAssetSlot);
        return lease != nullptr ? lease->Object() : ObjectHandle{};
    }

    // 로드를 끝내고 두 frame을 돈다.
    bool Settle() noexcept {
        return cooked.Settle() && world.engine->RunFrame() && world.engine->RunFrame();
    }

    ConditionLogs logs;
    DefinitionScene definitions;
    // 정의의 기본 행동이다.
    ObjectHandle behavior;
    NativeTagBinding binding;
    test::ai_cooked::AiCookedScene cooked;
    test::ai_cooked::AiAssetWorld world;
};

} // namespace rocks::smart_object_test
