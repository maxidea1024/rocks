#include "AbilityConsole.h"
#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityTaskAccess.h"
#include "AbilityTemplateStore.h"
#include "AbilityWorldState.h"
#include "ActiveEffectList.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilityInputMap.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/CheckAttributeDefaults.h>
#include <Abilities/TagEffectTable.generated.h>
#include <Abilities/TagEffectTable.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/FindAssetManager.h>
#include <GameplayTasks/GameplayTask.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AbilityWorldSubsystem)

namespace rocks {

namespace {

// 효과가 돌 수 있는 World다. 편집 World와 실행하지 않는 World에는 만들지 않는다.
bool AbilityWorldSubsystemWanted(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview;
}

// 등록된 능력 컴포넌트 모두의 상태를 out에 담는다. 오류: 할당 실패.
Result<void> CollectAbilitySystems(World& world,
                                   Array<SharedPtr<detail::AbilitySystemState>>& out) noexcept {
    Array<ObjectHandle> components(out.GetAllocator());
    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const auto count = world.GetComponents(actor, {});
        if (!collected || !count) {
            return;
        }

        collected = components.TryResize(count.Value());
        if (!collected || !world.GetComponents(actor, components.View())) {
            return;
        }

        for (const ObjectHandle component : components) {
            SharedPtr<detail::AbilitySystemState> state =
                detail::AbilitySystemAccess::StateOf(world, component);
            if (state && collected) {
                collected = out.TryPushBack(Move(state));
            }
        }
    });
    return collected;
}

// 입력이 눌려 있는 컴포넌트마다 한 번씩 처리한다.
void TickAbilityInputs(detail::AbilityWorldState& state, bool paused) noexcept {
    // 하는 동안 새로 눌린 것은 다음 프레임부터 본다.
    Array<WeakPtr<detail::AbilitySystemState>>& users = state.inputUsers;
    const usize count = users.Size();
    for (usize index = 0; index < count; ++index) {
        if (const SharedPtr<detail::AbilitySystemState> user = users[index].Lock()) {
            user->TickInput(paused);
        }
    }

    usize index = 0;
    while (index < users.Size()) {
        const SharedPtr<detail::AbilitySystemState> user = users[index].Lock();
        if (user && user->KeepsInputTick()) {
            ++index;
        } else {
            (void)users.TryRemoveAt(index);
        }
    }
}

} // namespace

WorldSubsystemType AbilityWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AbilityWorldSubsystem>();
    type.name = "AbilityWorldSubsystem";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto made = UniquePtr<AbilityWorldSubsystem>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<WorldSubsystem>>::Success(
                          UniquePtr<WorldSubsystem>(Move(made.Value())))
                    : Result<UniquePtr<WorldSubsystem>>::Failure(made.Error());
    };
    type.shouldCreate = &AbilityWorldSubsystemWanted;
    return type;
}

AbilityWorldSubsystem::AbilityWorldSubsystem(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

AbilityWorldSubsystem::~AbilityWorldSubsystem() = default;

Result<void> AbilityWorldSubsystem::Initialize(World& world) noexcept {
    auto state = SharedPtr<detail::AbilityWorldState>::TryMake(*allocator_, world, *allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    auto templates =
        UniquePtr<detail::AbilityTemplateStore>::TryMake(*allocator_, *state.Value(), *allocator_);
    if (!templates) {
        return Result<void>::Failure(templates.Error());
    }

    if (auto opened = templates.Value()->Open(world.Tags()); !opened) {
        return opened;
    }

    state_ = Move(state.Value());
    templates_ = Move(templates.Value());
    state_->templates = templates_.Get();
    AssetManager* const manager = FindAssetManager(world);
    return manager != nullptr ? templates_->BindManager(*manager) : Result<void>::Success();
}

void AbilityWorldSubsystem::PreDeinitialize(World&) noexcept {
    // 스크립트를 돌리는 Subsystem이 떠나기 전에 그 객체를 놓는다.
    if (state_) {
        state_->effectScripts.Close();
    }
}

void AbilityWorldSubsystem::Deinitialize(World& world) noexcept {
    if (state_) {
        state_->closing = true;
        state_->templates = nullptr;
        world.CancelAfterScriptCall(state_.Get());
    }

    if (templates_) {
        templates_->Close();
    }
}

Result<AbilityTemplateLease>
AbilityWorldSubsystem::Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept {
    return effect.objectPath.IsEmpty()
               ? templates_->Load(effect.asset, TypeIdOf<AbilityEffect>())
               : Result<AbilityTemplateLease>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityTemplateLease>
AbilityWorldSubsystem::Preload(const SoftObjectRef<TagEffectTable>& table) noexcept {
    return table.objectPath.IsEmpty()
               ? templates_->Load(table.asset, TypeIdOf<TagEffectTable>())
               : Result<AbilityTemplateLease>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityTemplateLease>
AbilityWorldSubsystem::Preload(const SoftObjectRef<AbilityDefinition>& definition) noexcept {
    return definition.objectPath.IsEmpty()
               ? templates_->Load(definition.asset, TypeIdOf<AbilityDefinition>())
               : Result<AbilityTemplateLease>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityTemplateLease>
AbilityWorldSubsystem::Preload(const SoftObjectRef<AbilityInputMap>& map) noexcept {
    return map.objectPath.IsEmpty()
               ? templates_->Load(map.asset, TypeIdOf<AbilityInputMap>())
               : Result<AbilityTemplateLease>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityTemplateLease>
AbilityWorldSubsystem::Preload(const SoftObjectRef<AbilityKit>& kit) noexcept {
    return kit.objectPath.IsEmpty()
               ? templates_->Load(kit.asset, TypeIdOf<AbilityKit>())
               : Result<AbilityTemplateLease>::Failure(ErrorCode::InvalidArgument);
}

SharedPtr<const AbilityTemplateSet>
AbilityWorldSubsystem::FindTemplates(AssetId effect) const noexcept {
    return templates_->Find(effect, TypeIdOf<AbilityEffect>());
}

Result<void> AbilityWorldSubsystem::BindManager(AssetManager& manager) noexcept {
    return templates_->BindManager(manager);
}

AssetManager* AbilityWorldSubsystem::Manager() const noexcept {
    return templates_->Manager();
}

Result<AttributeDefaultsHandle>
AbilityWorldSubsystem::AddAttributeDefaults(Span<const AttributeSetEntry> entries) noexcept {
    using Added = Result<AttributeDefaultsHandle>;
    StringBuilder<> problem(*allocator_);
    if (auto checked = CheckAttributeDefaults(state_->world.Objects(), entries, problem);
        !checked) {
        if (!problem.View().IsEmpty()) {
            Log::Error(LogAbilities, "The attribute defaults cannot be used: {Problem}",
                       problem.View());
        }

        return Added::Failure(checked.Error());
    }

    auto made = SharedPtr<detail::AttributeDefaultsGroup>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Added::Failure(made.Error());
    }

    for (const AttributeSetEntry& entry : entries) {
        auto copy = made.Value()->entries.TryEmplaceBack(*allocator_);
        if (!copy) {
            return Added::Failure(copy.Error());
        }

        copy.Value()->set = entry.set;
        if (auto copied = copy.Value()->initial.TryAppend(entry.initial.View()); !copied) {
            return Added::Failure(copied.Error());
        }
    }

    AttributeDefaultsHandle handle;
    handle.group_ = Move(made.Value());
    Array<WeakPtr<const detail::AttributeDefaultsGroup>>& groups = state_->attributeDefaults;
    for (usize index = groups.Size(); index-- > 0;) {
        if (!groups[index].Lock()) {
            (void)groups.TryRemoveAt(index);
        }
    }

    auto listed = groups.TryPushBack(WeakPtr<const detail::AttributeDefaultsGroup>(handle.group_));
    return listed ? Added::Success(Move(handle)) : Added::Failure(listed.Error());
}

Result<void> AbilityWorldSubsystem::SetCueSink(IAbilityCueSink& sink) noexcept {
    if (state_->cueSink == &sink) {
        return Result<void>::Success();
    }

    if (state_->cueSink != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    state_->cueSink = &sink;
    templates_->PreloadCues(sink);
    return Result<void>::Success();
}

void AbilityWorldSubsystem::ClearCueSink(const IAbilityCueSink& sink) noexcept {
    if (state_ && state_->cueSink == &sink) {
        state_->cueSink = nullptr;
    }
}

void AbilityWorldSubsystem::FollowTemplates(World& world) noexcept {
    const uint64 replacements = templates_->Replacements();
    if (replacements == followedReplacements_) {
        return;
    }

    // 바꾸며 부른 게임 코드가 Actor와 컴포넌트를 더하거나 없앨 수 있으므로 먼저 모은다.
    Array<SharedPtr<detail::AbilitySystemState>> systems(*allocator_);
    if (auto collected = CollectAbilitySystems(world, systems); !collected) {
        Log::Error(LogAbilities,
                   "The saved ability assets could not be given to the running abilities: {Error}. "
                   "This is tried again in the next frame",
                   ErrorCodeName(collected.Error()));
        return;
    }

    followedReplacements_ = replacements;
    for (const SharedPtr<detail::AbilitySystemState>& system : systems) {
        system->FollowTemplates();
    }
}

void AbilityWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    ++state_->frame;
    state_->wasPaused = context.paused;
    templates_->Update();
    FollowTemplates(world);
    if (state_->console != nullptr) {
        state_->console->Update();
    }

    if (context.paused) {
        TickAbilityInputs(*state_, true);
        return;
    }

    const double limit = world.Clock().GameTimeSeconds();
    detail::EffectSchedule::Item item;
    // 일을 하는 동안 새로 생긴 일도 지난 시각이면 이번에 한다. 그런 일은 언제나 1ms 넘게 뒤라
    // 끝난다(4.4절).
    while (state_->schedule.PopDue(limit, item)) {
        state_->itemTime.Emplace(item.time);
        if (item.kind == detail::EffectScheduleKind::Timer) {
            if (const SharedPtr<GameplayTask> task = item.task.Lock()) {
                detail::AbilityTaskAccess::RunTimer(static_cast<AbilityTask&>(*task));
            }
        } else if (const SharedPtr<detail::AbilitySystemState> owner = item.owner.Lock()) {
            owner->Effects().RunDue(item.serial, item.kind);
        }
    }

    state_->itemTime.Reset();
    // 이번 프레임에 끝난 재사용 대기가 이미 풀렸다.
    TickAbilityInputs(*state_, false);
}

} // namespace rocks
