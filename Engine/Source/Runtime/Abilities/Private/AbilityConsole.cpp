#include "AbilityConsole.h"

#include "AbilityGrant.h"
#include "AbilityList.h"
#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityText.h"
#include "AbilityWorldState.h"
#include "ActiveEffect.h"
#include "ConsoleChoices.h"
#include "ConsoleTarget.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/DescribeAbilities.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Object/SoftObjectRef.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr float DefaultLevel = 1.0f;

// arguments가 수로 시작하면 그것을 떼어 돌려준다. 아니면 1이다. 쓸 수 없는 수면 out에 알리고
// 비었다.
Optional<float> TakeLevel(StringView& arguments, StringBuilderBase& out) noexcept {
    const StringView text = arguments.TrimAscii();
    usize end = 0;
    while (end < text.ByteCount() && text.Data()[end] != ' ' && text.Data()[end] != '\t') {
        ++end;
    }

    const StringView number = text.SliceBytes(0, end);
    const auto level = TryParseFloat(number);
    if (level ? !math::IsFinite(level.Value()) : level.Error() == ErrorCode::Overflow) {
        out.AppendFormat("{} can't be a level\n", number);
        return {};
    }

    if (!level) {
        return DefaultLevel;
    }

    arguments = text.SliceBytes(end, text.ByteCount() - end);
    return level.Value();
}

usize CountEffects(const AbilitySystemState& state) noexcept {
    usize count = 0;
    (void)state.Effects().ForEach([&](const ActiveEffect&) noexcept {
        ++count;
        return Result<void>::Success();
    });
    return count;
}

usize CountAbilities(const AbilitySystemState& state) noexcept {
    usize count = 0;
    for (const SharedPtr<AbilityGrant>& grant : state.Abilities().Grants()) {
        count += grant->gone ? 0 : 1;
    }

    return count;
}

} // namespace

AbilityConsole::AbilityConsole(Allocator& allocator) noexcept
    : allocator_(&allocator), pending_(allocator) {
}

AbilityConsole::~AbilityConsole() = default;

// --- World ---

void AbilityConsole::Open(World& world) noexcept {
    if (world_ != nullptr) {
        Close(*world_);
    }

    world_ = &world;
}

void AbilityConsole::Close(const World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    for (const PendingEffect& effect : pending_) {
        Log::Warning(LogAbilities, "{Asset} is not applied, because the world closed",
                     effect.asset.View());
    }

    pending_.Clear();
    const auto* const subsystem = world_->GetSubsystem<AbilityWorldSubsystem>();
    if (subsystem != nullptr && subsystem->State() && subsystem->State()->console == this) {
        subsystem->State()->console = nullptr;
    }

    world_ = nullptr;
}

void AbilityConsole::Update() noexcept {
    for (usize index = 0; index < pending_.Size();) {
        if (!pending_[index].lease.IsFinished()) {
            ++index;
            continue;
        }

        // 효과를 들은 게임 코드가 콘솔을 다시 쓸 수 있으므로 먼저 뺀다.
        const PendingEffect effect = Move(pending_[index]);
        (void)pending_.TryRemoveAt(index, 1);
        StringBuilder<> text(*allocator_);
        const bool applied = ApplyLoaded(effect, text);
        if (applied) {
            Log::Info(LogAbilities, "{Result}", text.View().TrimAsciiEnd());
        } else {
            Log::Warning(LogAbilities, "{Result}", text.View().TrimAsciiEnd());
        }
    }
}

// --- 찾기 ---

Optional<AbilityConsole::Target> AbilityConsole::FindTarget(StringView actor, Use use,
                                                            StringBuilderBase& out) noexcept {
    if (world_ == nullptr) {
        out.Append("no game world is open\n");
        return {};
    }

    const ObjectHandle component = FindConsoleTarget(*world_, actor, out);
    if (component.IsNull()) {
        return {};
    }

    SharedPtr<AbilitySystemState> state = AbilitySystemAccess::StateOf(*world_, component);
    if (!state || state->IsClosed()) {
        out.Append("the ability system hasn't started\n");
        return {};
    }

    const ObjectHandle owner = state->Component().GetOwner();
    if (use == Use::Change && !state->Abilities().HasAuthority()) {
        AppendObjectName(*world_, owner, out);
        out.Append(" belongs to the server, so run this command there\n");
        return {};
    }

    return Target{Move(state), component, owner};
}

Optional<AbilityConsole::Chosen> AbilityConsole::FindAbility(const Target& target,
                                                             StringView ability,
                                                             StringBuilderBase& out) noexcept {
    ConsoleChoices choices("ability", *allocator_);
    for (const SharedPtr<AbilityGrant>& grant : target.state->Abilities().Grants()) {
        if (!grant->gone && !grant->IsLeaving()) {
            choices.Add(grant->serial, [&](StringBuilderBase& name) noexcept {
                AppendAbilityName(*world_, *grant, name);
            });
        }
    }

    return Choose(choices, ability, out);
}

Optional<AbilityConsole::Chosen> AbilityConsole::FindEffect(const Target& target, StringView effect,
                                                            StringBuilderBase& out) noexcept {
    ConsoleChoices choices("effect", *allocator_);
    (void)target.state->Effects().ForEach([&](const ActiveEffect& active) noexcept {
        choices.Add(active.serial, [&](StringBuilderBase& name) noexcept {
            name.Append(active.Spec().Effect().name.View());
        });
        return Result<void>::Success();
    });
    return Choose(choices, effect, out);
}

Optional<AbilityConsole::Chosen> AbilityConsole::Choose(const ConsoleChoices& choices,
                                                        StringView text,
                                                        StringBuilderBase& out) noexcept {
    const Optional<usize> index = choices.Choose(text, out);
    if (!index.HasValue()) {
        return {};
    }

    Chosen chosen{choices.Number(index.Value()), String(*allocator_)};
    if (auto copied = chosen.name.TryAppend(choices.Name(index.Value())); !copied) {
        out.AppendFormat("can't remember the name ({})\n", ErrorCodeName(copied.Error()));
        return {};
    }

    return chosen;
}

Optional<AssetId> AbilityConsole::FindAsset(StringView asset, TypeId type, StringView kind,
                                            StringBuilderBase& out) noexcept {
    const auto* const subsystem = world_->GetSubsystem<AbilityWorldSubsystem>();
    const AssetManager* const manager = subsystem != nullptr ? subsystem->Manager() : nullptr;
    if (manager == nullptr) {
        out.Append("this world can't load assets\n");
        return {};
    }

    auto id = manager->FindByPath(asset);
    if (!id && (id.Error() == ErrorCode::NotFound || id.Error() == ErrorCode::InvalidArgument)) {
        // 경로를 모르는 에셋은 id로 적힌다. id는 경로의 문법이 아니다.
        const auto parsed = AssetId::TryParse(asset);
        id = parsed ? Result<AssetId>::Success(parsed.Value())
                    : Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    const auto found = id ? manager->AssetType(id.Value()) : Result<TypeId>::Failure(id.Error());
    if (!found) {
        if (found.Error() == ErrorCode::NotFound) {
            out.AppendFormat("there is no asset \"{}\"\n", asset);
        } else {
            out.AppendFormat("can't look for \"{}\" ({})\n", asset, ErrorCodeName(found.Error()));
        }

        return {};
    }

    if (found.Value() != type) {
        out.AppendFormat("\"{}\" is not {}\n", asset, kind);
        return {};
    }

    return id.Value();
}

// --- 보기 ---

void AbilityConsole::List(StringBuilderBase& out) noexcept {
    if (world_ == nullptr) {
        out.Append("no game world is open\n");
        return;
    }

    bool found = false;
    world_->ForEachActor([&](ObjectHandle actor) noexcept {
        // 대상으로 고를 수 없는 것이다.
        if (world_->IsDestroyRequested(actor)) {
            return;
        }

        const ObjectHandle component =
            world_->FindComponent(actor, TypeIdOf<AbilitySystemComponent>());
        const SharedPtr<AbilitySystemState> state =
            AbilitySystemAccess::StateOf(*world_, component);
        if (!state || state->IsClosed()) {
            return;
        }

        found = true;
        AppendObjectName(*world_, actor, out);
        out.Append(": avatar ");
        AppendObjectName(*world_, state->Component().AvatarActor(), out);
        out.AppendFormat(", abilities {}, effects {}\n", CountAbilities(*state),
                         CountEffects(*state));
    });
    if (!found) {
        out.Append("no Actor has an ability system\n");
    }
}

void AbilityConsole::Dump(StringView actor, StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Read, out);
    if (!target.HasValue()) {
        return;
    }

    if (auto described = DescribeAbilities(*world_, target.Value().component, out); !described) {
        out.AppendFormat("can't describe the ability system ({})\n",
                         ErrorCodeName(described.Error()));
    }
}

void AbilityConsole::Why(StringView ability, StringView actor, StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Read, out);
    if (!target.HasValue()) {
        return;
    }

    if (const Optional<Chosen> chosen = FindAbility(target.Value(), ability, out);
        chosen.HasValue()) {
        (void)Explain(target.Value(), chosen.Value(), out);
    }
}

Optional<AbilityFailure> AbilityConsole::Explain(const Target& target, const Chosen& ability,
                                                 StringBuilderBase& out) noexcept {
    const auto explained = world_->With<AbilitySystemComponent>(
        target.component, [&](AbilitySystemComponent& abilities) noexcept {
            return abilities.ExplainActivation(AbilityHandle(target.component, ability.serial),
                                               out);
        });
    if (!explained) {
        out.AppendFormat("can't check {} ({})\n", ability.name.View(),
                         ErrorCodeName(explained.Error()));
        return {};
    }

    return explained.Value();
}

// --- 능력 ---

void AbilityConsole::Give(StringView asset, StringView arguments, StringBuilderBase& out) noexcept {
    const Optional<float> level = TakeLevel(arguments, out);
    const Optional<Target> target =
        level.HasValue() ? FindTarget(arguments, Use::Change, out) : Optional<Target>{};
    if (!target.HasValue()) {
        return;
    }

    const Optional<AssetId> id = FindAsset(asset, TypeIdOf<AbilityDefinition>(), "an ability", out);
    if (!id.HasValue()) {
        return;
    }

    SoftObjectRef<AbilityDefinition> definition(*allocator_);
    bool isLoading = false;
    const auto given = world_->With<AbilitySystemComponent>(
        target.Value().component, [&](AbilitySystemComponent& abilities) noexcept {
            using Given = Result<AbilityHandle>;
            if (auto assigned = definition.TryAssign(id.Value(), {}); !assigned) {
                return Given::Failure(assigned.Error());
            }

            auto made = abilities.GiveAbility(definition, level.Value());
            isLoading = made && abilities.AbilityData(made.Value()) == nullptr;
            return made;
        });
    if (!given) {
        out.AppendFormat("can't give {} ({})\n", asset, ErrorCodeName(given.Error()));
        return;
    }

    AppendObjectName(*world_, target.Value().actor, out);
    out.AppendFormat(" has {} as ability {}, level {:.6g}{}\n", asset, given.Value().serial,
                     level.Value(), isLoading ? StringView("; it is still loading") : StringView());
}

void AbilityConsole::Activate(StringView ability, StringView actor,
                              StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Change, out);
    if (!target.HasValue()) {
        return;
    }

    const Optional<Chosen> found = FindAbility(target.Value(), ability, out);
    if (!found.HasValue()) {
        return;
    }

    const Chosen& chosen = found.Value();
    const AbilityHandle handle(target.Value().component, chosen.serial);
    const auto activated = world_->With<AbilitySystemComponent>(
        target.Value().component,
        [&](AbilitySystemComponent& abilities) noexcept { return abilities.TryActivate(handle); });
    if (!activated) {
        out.AppendFormat("can't start {} ({})\n", chosen.name.View(),
                         ErrorCodeName(activated.Error()));
        return;
    }

    switch (activated.Value().outcome) {
    case AbilityActivationOutcome::Started:
        out.AppendFormat("{} started\n", chosen.name.View());
        return;
    case AbilityActivationOutcome::Deferred:
        out.AppendFormat("{} starts when its running function returns\n", chosen.name.View());
        return;
    case AbilityActivationOutcome::Refused:
        break;
    }

    out.AppendFormat("{} didn't start: {}\n", chosen.name.View(),
                     AbilityFailureName(activated.Value().failure));
    StringBuilder<> why(*allocator_);
    const Optional<AbilityFailure> now = Explain(target.Value(), chosen, why);
    if (now.HasValue() && now.Value() == AbilityFailure::None) {
        out.Append("nothing blocks it now, so something stopped it while it was starting\n");
    } else {
        out.Append(why.View());
    }
}

void AbilityConsole::Cancel(StringView ability, StringView actor, StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Change, out);
    if (!target.HasValue()) {
        return;
    }

    const Optional<Chosen> found = FindAbility(target.Value(), ability, out);
    if (!found.HasValue()) {
        return;
    }

    const StringView name = found.Value().name.View();
    const AbilityHandle handle(target.Value().component, found.Value().serial);
    const auto cancelled = world_->With<AbilitySystemComponent>(
        target.Value().component, [&](AbilitySystemComponent& abilities) noexcept {
            return abilities.CancelAbility(handle);
        });
    if (!cancelled) {
        out.AppendFormat("can't cancel {} ({})\n", name, ErrorCodeName(cancelled.Error()));
    } else if (cancelled.Value() == 0) {
        out.AppendFormat("nothing of {} was cancelled\n", name);
    } else {
        out.AppendFormat("{} was cancelled\n", name);
    }
}

// --- 효과 ---

void AbilityConsole::Apply(StringView asset, StringView arguments,
                           StringBuilderBase& out) noexcept {
    const Optional<float> level = TakeLevel(arguments, out);
    const Optional<Target> target =
        level.HasValue() ? FindTarget(arguments, Use::Change, out) : Optional<Target>{};
    if (!target.HasValue()) {
        return;
    }

    const Optional<AssetId> id = FindAsset(asset, TypeIdOf<AbilityEffect>(), "an effect", out);
    if (!id.HasValue()) {
        return;
    }

    PendingEffect effect{
        {}, String(*allocator_), target.Value().component, target.Value().actor, level.Value()};
    SoftObjectRef<AbilityEffect> ref(*allocator_);
    auto* const subsystem = world_->GetSubsystem<AbilityWorldSubsystem>();
    auto prepared = effect.asset.TryAppend(asset);
    if (prepared) {
        prepared = ref.TryAssign(id.Value(), {});
    }

    if (prepared) {
        auto lease = subsystem->Preload(ref);
        prepared = lease ? Result<void>::Success() : Result<void>::Failure(lease.Error());
        if (lease) {
            effect.lease = Move(lease.Value());
        }
    }

    if (prepared && !effect.lease.IsFinished()) {
        prepared = pending_.TryPushBack(Move(effect));
        if (prepared) {
            subsystem->State()->console = this;
            out.AppendFormat("{} is loading; the result goes to the log\n", asset);
            return;
        }
    }

    if (!prepared) {
        out.AppendFormat("can't apply {} ({})\n", asset, ErrorCodeName(prepared.Error()));
        return;
    }

    (void)ApplyLoaded(effect, out);
}

bool AbilityConsole::ApplyLoaded(const PendingEffect& effect, StringBuilderBase& out) noexcept {
    const StringView asset = effect.asset.View();
    if (!effect.lease.IsReady()) {
        out.AppendFormat("{} is not applied, because it couldn't be loaded ({})\n", asset,
                         ErrorCodeName(effect.lease.Error()));
        return false;
    }

    // 읽는 동안 Actor나 컴포넌트가 사라졌을 수 있다.
    if (!AbilitySystemAccess::StateOf(*world_, effect.component)) {
        out.AppendFormat("{} is not applied, because ", asset);
        AppendObjectName(*world_, effect.actor, out);
        out.Append(world_->HasActor(effect.actor) ? StringView(" has no ability system any more\n")
                                                  : StringView(" left the world\n"));
        return false;
    }

    const auto applied = world_->With<AbilitySystemComponent>(
        effect.component, [&](AbilitySystemComponent& abilities) noexcept {
            using Applied = Result<AbilityEffectApplied>;
            const auto spec = abilities.MakeEffectSpec(effect.lease.Templates(),
                                                       AbilityTemplateSet::Root, effect.level);
            return spec ? abilities.ApplyEffect(spec.Value()) : Applied::Failure(spec.Error());
        });
    if (!applied) {
        out.AppendFormat("can't apply {} ({})\n", asset, ErrorCodeName(applied.Error()));
        return false;
    }

    const AbilityEffectApplied& result = applied.Value();
    AppendObjectName(*world_, effect.actor, out);
    out.Append(": ");
    if (result.outcome == AbilityEffectOutcome::Refused) {
        out.AppendFormat("{} was refused: {}\n", asset, AbilityEffectRefusalName(result.refusal));
        return false;
    }

    out.AppendFormat("{} was applied at level {:.6g}", asset, effect.level);
    if (result.outcome == AbilityEffectOutcome::Attached) {
        out.AppendFormat(" as effect {}", result.effect.serial);
    }

    if (result.skippedModifiers != 0) {
        out.AppendFormat(", {} changes skipped (the attribute is missing)",
                         result.skippedModifiers);
    }

    if (result.failedModifiers != 0) {
        out.AppendFormat(", {} changes failed (the log says why)", result.failedModifiers);
    }

    out.Append("\n");
    return true;
}

void AbilityConsole::Remove(StringView effect, StringView actor, StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Change, out);
    if (!target.HasValue()) {
        return;
    }

    const Optional<Chosen> found = FindEffect(target.Value(), effect, out);
    if (!found.HasValue()) {
        return;
    }

    const StringView name = found.Value().name.View();
    const AbilityEffectHandle handle(target.Value().component, found.Value().serial);
    const auto removed = world_->With<AbilitySystemComponent>(
        target.Value().component,
        [&](AbilitySystemComponent& abilities) noexcept { return abilities.RemoveEffect(handle); });
    if (removed) {
        out.AppendFormat("{} was removed\n", name);
    } else {
        out.AppendFormat("can't remove {} ({})\n", name, ErrorCodeName(removed.Error()));
    }
}

// --- 수치 ---

void AbilityConsole::SetAttribute(StringView attribute, float value, StringView actor,
                                  StringBuilderBase& out) noexcept {
    const Optional<Target> target = FindTarget(actor, Use::Change, out);
    if (!target.HasValue()) {
        return;
    }

    ConsoleChoices choices("attribute", *allocator_);
    Array<AttributeKey> keys(*allocator_);
    const auto listed =
        target.Value().state->Attributes().ForEachValue([&](const AttributeNode& node) noexcept {
            choices.Add(0,
                        [&](StringBuilderBase& name) noexcept { AppendAttributeName(node, name); });
            return keys.TryPushBack(node.key);
        });
    if (!listed) {
        out.AppendFormat("can't look for the attribute ({})\n", ErrorCodeName(listed.Error()));
        return;
    }

    const Optional<usize> chosen = choices.Choose(attribute, out);
    if (!chosen.HasValue()) {
        return;
    }

    const StringView name = choices.Name(chosen.Value());
    const AttributeKey& key = keys[chosen.Value()];
    const auto changed = world_->With<AbilitySystemComponent>(
        target.Value().component, [&](AbilitySystemComponent& abilities) noexcept {
            using Changed = Result<Optional<AttributeValue>>;
            auto set = abilities.SetAttributeBase(key, value);
            return set ? Changed::Success(abilities.Attribute(key)) : Changed::Failure(set.Error());
        });
    if (!changed) {
        out.AppendFormat("can't change {} ({})\n", name, ErrorCodeName(changed.Error()));
    } else if (!changed.Value().HasValue()) {
        // 바뀐 값을 들은 게임 코드가 묶음을 뗐다.
        out.AppendFormat("{} is gone\n", name);
    } else {
        const AttributeValue& now = changed.Value().Value();
        out.AppendFormat("{} is {:.6g} (base {:.6g})\n", name, now.currentValue, now.baseValue);
    }
}

} // namespace rocks::detail
