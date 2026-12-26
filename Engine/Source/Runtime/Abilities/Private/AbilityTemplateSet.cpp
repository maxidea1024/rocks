#include "AbilityDefinitionReader.h"
#include "AbilityEffectReader.h"
#include "AbilityInputMapReader.h"
#include "AbilityKitReader.h"
#include "TagEffectTableReader.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

namespace {

using Built = Result<SharedPtr<const AbilityTemplateSet>>;

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize AssetIdTextBytes = 64;

// 처음 만난 순서대로 에셋에 번호를 준다.
class AssetNumbers {
public:
    explicit AssetNumbers(Allocator& allocator) noexcept : found_(allocator), numbers_(allocator) {
    }

    usize Count() const noexcept {
        return found_.Size();
    }

    ObjectHandle Asset(usize number) const noexcept {
        return found_[number];
    }

    // asset의 번호다. 처음이면 새로 준다. 오류: 할당 실패.
    Result<uint32> NumberOf(ObjectHandle asset) noexcept {
        if (const uint32* const known = numbers_.Find(asset); known != nullptr) {
            return Result<uint32>::Success(*known);
        }

        const uint32 number = static_cast<uint32>(found_.Size());
        if (auto added = found_.TryPushBack(asset); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        if (auto added = numbers_.Insert(asset, number); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(number);
    }

    // linked마다 번호를 out 끝에 더한다. 오류: 할당 실패.
    Result<void> NumberAll(Span<const ObjectHandle> linked, Array<uint32>& out) noexcept {
        if (auto reserved = out.TryReserve(linked.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle asset : linked) {
            auto number = NumberOf(asset);
            if (!number) {
                return Result<void>::Failure(number.Error());
            }

            (void)out.TryPushBack(number.Value());
        }

        return Result<void>::Success();
    }

private:
    // 번호 순서다.
    Array<ObjectHandle> found_;
    HashMap<ObjectHandle, uint32> numbers_;
};

} // namespace

// 뿌리에서 닿는 효과와 능력을 차례로 읽는다. 처음 만날 때 번호를 주므로 서로를 가리켜도 끝난다.
class AbilityTemplateBuilder {
public:
    AbilityTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                           const tags::TagDictionary& dictionary, Allocator& allocator,
                           const AssetManager* manager) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          manager_(manager), effects_(allocator), abilities_(allocator) {
    }

    // 뿌리 효과가 effect인 사본이다.
    Built RunEffect(ObjectHandle effect) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        auto number = effects_.NumberOf(effect);
        return number ? ReadAll(Move(made.Value())) : Built::Failure(number.Error());
    }

    // 태그 효과 테이블 table의 사본이다.
    Built RunTable(ObjectHandle table) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        auto read = ReadTable(table, made.Value()->tagEffects_);
        return read ? ReadAll(Move(made.Value())) : Built::Failure(read.Error());
    }

    // 능력 정의 definition의 사본이다.
    Built RunDefinition(ObjectHandle definition) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        made.Value()->rootsAbility_ = true;
        auto number = abilities_.NumberOf(definition);
        return number ? ReadAll(Move(made.Value())) : Built::Failure(number.Error());
    }

    // 능력 입력 표 map의 사본이다.
    Built RunInputMap(ObjectHandle map) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        auto read = ReadInputMap(map, made.Value()->inputs_);
        return read ? ReadAll(Move(made.Value())) : Built::Failure(read.Error());
    }

    // AbilityKit 에셋 kit의 사본이다.
    Built RunKit(ObjectHandle kit) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        made.Value()->kit_.Emplace(allocator_);
        auto read = ReadKit(kit, made.Value()->kit_.Value());
        return read ? ReadAll(Move(made.Value())) : Built::Failure(read.Error());
    }

private:
    // 번호를 준 것과 거기서 닿는 것을 모두 읽는다.
    Built ReadAll(SharedPtr<AbilityTemplateSet> made) noexcept {
        Array<AbilityEffectTemplate>& effects = made->effects_;
        Array<AbilityDefinitionTemplate>& abilities = made->abilities_;
        while (effects.Size() < effects_.Count() || abilities.Size() < abilities_.Count()) {
            const bool readsEffect = effects.Size() < effects_.Count();
            auto read = readsEffect ? ReadNextEffect(effects) : ReadNextAbility(abilities);
            if (!read) {
                return Built::Failure(read.Error());
            }
        }

        if (broken_) {
            return Built::Failure(ErrorCode::InvalidArgument);
        }

        if (auto collected = CollectCues(*made); !collected) {
            return Built::Failure(collected.Error());
        }

        return Built::Success(SharedPtr<const AbilityTemplateSet>(Move(made)));
    }

    // 읽은 것이 보낼 수 있는 연출 신호를 모은다.
    static Result<void> CollectCues(AbilityTemplateSet& made) noexcept {
        for (const AbilityEffectTemplate& effect : made.effects_) {
            for (const EffectCueTemplate& cue : effect.cues) {
                if (auto added = AddCues(cue.tags, made.cueTags_); !added) {
                    return added;
                }
            }
        }

        for (const AbilityDefinitionTemplate& ability : made.abilities_) {
            if (auto added = AddCues(ability.extraCues, made.cueTags_); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    static Result<void> AddCues(const tags::TagIdSet& cues, tags::TagIdSet& out) noexcept {
        for (const tags::TagId tag : cues.Tags()) {
            if (auto added = out.TryAdd(tag); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadNextEffect(Array<AbilityEffectTemplate>& out) noexcept {
        const ObjectHandle effect = effects_.Asset(out.Size());
        auto added = out.TryEmplaceBack(dictionary_, allocator_);
        return added ? ReadEffect(effect, *added.Value()) : Result<void>::Failure(added.Error());
    }

    Result<void> ReadNextAbility(Array<AbilityDefinitionTemplate>& out) noexcept {
        const ObjectHandle ability = abilities_.Asset(out.Size());
        auto added = out.TryEmplaceBack(dictionary_, allocator_);
        return added ? ReadDefinition(ability, *added.Value())
                     : Result<void>::Failure(added.Error());
    }

    Result<void> ReadTable(ObjectHandle table, Array<TagEffectTemplate>& out) noexcept {
        Array<TagEffectIssue> issues(allocator_);
        TagEffectTableReader reader(assets_, access_, dictionary_, allocator_, issues);
        if (auto read = reader.Read(table, out); !read) {
            return read;
        }

        if (!issues.IsEmpty()) {
            String name(allocator_);
            if (auto named = ReadName(table, reader.Asset(), name); !named) {
                return named;
            }

            for (const TagEffectIssue& issue : issues) {
                broken_ = true;
                Log::Error(LogAbilities, "Tag Effect Table ({Asset}): {Problem} (entry {Entry})",
                           name, DescribeTagEffectIssue(issue.kind), issue.entry);
            }
        }

        Array<uint32> numbers(allocator_);
        if (auto numbered = effects_.NumberAll(reader.Linked(), numbers); !numbered) {
            return numbered;
        }

        for (TagEffectTemplate& entry : out) {
            for (Array<uint32>* const list : {&entry.positive.effects, &entry.opposing.effects}) {
                for (uint32& effect : *list) {
                    effect = numbers[effect];
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadInputMap(ObjectHandle map, Array<AbilityInputTemplate>& out) noexcept {
        Array<AbilityInputIssue> issues(allocator_);
        AbilityInputMapReader reader(assets_, access_, dictionary_, issues);
        if (auto read = reader.Read(map, out); !read) {
            return read;
        }

        if (issues.IsEmpty()) {
            return Result<void>::Success();
        }

        broken_ = true;
        String name(allocator_);
        if (auto named = ReadName(map, reader.Asset(), name); !named) {
            return named;
        }

        for (const AbilityInputIssue& issue : issues) {
            Log::Error(LogAbilities, "Ability Input Map ({Asset}): {Problem} ({Field} {Entry})",
                       name, DescribeAbilityInputIssue(issue.kind),
                       DescribeAbilityInputUse(issue.use), issue.entry);
        }

        return Result<void>::Success();
    }

    Result<void> ReadKit(ObjectHandle kit, AbilityKitTemplate& out) noexcept {
        Array<AbilityKitIssue> issues(allocator_);
        AbilityKitReader reader(assets_, access_, dictionary_, allocator_, issues);
        if (auto read = reader.Read(kit, out); !read) {
            return read;
        }

        if (auto named = ReadName(kit, out.asset, out.name); !named) {
            return named;
        }

        for (const AbilityKitIssue& issue : issues) {
            broken_ = true;
            Log::Error(LogAbilities, "Ability Kit ({Asset}): {Problem} ({Part} {Item})", out.name,
                       DescribeAbilityKitIssue(issue.kind), AbilityKitPartName(issue.part),
                       issue.item);
        }

        // 읽는 쪽이 적은 자리를 이 묶음의 번호로 바꾼다.
        Array<uint32> effects(allocator_);
        if (auto numbered = effects_.NumberAll(reader.LinkedEffects(), effects); !numbered) {
            return numbered;
        }

        Array<uint32> abilities(allocator_);
        if (auto numbered = abilities_.NumberAll(reader.LinkedAbilities(), abilities); !numbered) {
            return numbered;
        }

        for (AbilityKitTemplate::Effect& entry : out.effects) {
            entry.effect = effects[entry.effect];
        }

        for (AbilityKitTemplate::Ability& entry : out.abilities) {
            entry.ability = abilities[entry.ability];
        }

        return Result<void>::Success();
    }

    Result<void> ReadDefinition(ObjectHandle definition, AbilityDefinitionTemplate& out) noexcept {
        Array<AbilityDefinitionIssue> issues(allocator_);
        AbilityDefinitionReader reader(assets_, access_, dictionary_, allocator_, issues);
        if (auto read = reader.Read(definition, out); !read) {
            return read;
        }

        if (auto named = ReadName(definition, out.asset, out.name); !named) {
            return named;
        }

        for (const AbilityDefinitionIssue& issue : issues) {
            broken_ = true;
            Log::Error(LogAbilities, "Ability Definition ({Asset}): {Problem} ({Part} {Item})",
                       out.name, DescribeAbilityDefinitionIssue(issue.kind),
                       AbilityDefinitionPartName(issue.part), issue.item);
        }

        // 읽는 쪽이 적은 자리를 이 묶음의 번호로 바꾼다.
        Array<uint32> numbers(allocator_);
        if (auto numbered = effects_.NumberAll(reader.Linked(), numbers); !numbered) {
            return numbered;
        }

        for (AbilityDefinitionTemplate::NamedEffect& entry : out.effects) {
            entry.effect = numbers[entry.effect];
        }

        for (Optional<uint32>* const effect : {&out.cost, &out.cooldown}) {
            if (effect->HasValue()) {
                *effect = numbers[effect->Value()];
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadEffect(ObjectHandle handle, AbilityEffectTemplate& out) noexcept {
        Array<AbilityEffectIssue> issues(allocator_);
        AbilityEffectReader reader(assets_, access_, dictionary_, allocator_, issues);
        if (auto read = reader.Read(handle, out); !read) {
            return read;
        }

        if (auto named = ReadName(handle, out.asset, out.name); !named) {
            return named;
        }

        for (const AbilityEffectIssue& issue : issues) {
            broken_ = true;
            Log::Error(LogAbilities, "Ability Effect ({Asset}): {Problem} ({Part} {Item})",
                       out.name, DescribeAbilityEffectIssue(issue),
                       AbilityEffectPartName(issue.part), issue.item);
        }

        if (auto numbered = NumberLinks(reader.Linked(), out); !numbered) {
            return numbered;
        }

        Array<uint32> abilities(allocator_);
        if (auto numbered = abilities_.NumberAll(reader.LinkedAbilities(), abilities); !numbered) {
            return numbered;
        }

        for (EffectAbilityGrantTemplate& grant : out.grantedAbilities) {
            grant.ability = abilities[grant.ability];
        }

        return Result<void>::Success();
    }

    // linked 안의 자리로 적힌 효과를 이 묶음의 번호로 바꾼다.
    Result<void> NumberLinks(Span<const ObjectHandle> linked, AbilityEffectTemplate& out) noexcept {
        Array<uint32> numbers(allocator_);
        if (auto numbered = effects_.NumberAll(linked, numbers); !numbered) {
            return numbered;
        }

        Array<uint32>* const lists[] = {&out.overflowEffects, &out.onCompleteAlways, &out.onExpired,
                                        &out.onRemovedEarly};
        for (Array<uint32>* const list : lists) {
            for (uint32& effect : *list) {
                effect = numbers[effect];
            }
        }

        for (EffectLinkTemplate& link : out.onApplied) {
            link.effect = numbers[link.effect];
        }

        for (EffectExecutionTemplate& execution : out.executions) {
            for (EffectLinkTemplate& link : execution.links) {
                link.effect = numbers[link.effect];
            }
        }

        return Result<void>::Success();
    }

    // 패키지의 대표 에셋은 이름이 비어 있으므로 경로로 부른다. 경로를 모르면 에셋 id다.
    Result<void> ReadName(ObjectHandle handle, AssetId asset, String& out) noexcept {
        if (auto named = assets_.GetName(access_, handle, out); !named) {
            return named;
        }

        if (!out.IsEmpty()) {
            return Result<void>::Success();
        }

        if (manager_ != nullptr) {
            if (const auto path = manager_->PathOf(asset)) {
                return out.TryAssign(path.Value());
            }
        }

        StringBuilder<AssetIdTextBytes> text(allocator_);
        if (auto formatted = text.TryAppendFormat("{}", asset); !formatted) {
            return formatted;
        }

        return out.TryAssign(text.View());
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    // 없어도 된다.
    const AssetManager* manager_;
    AssetNumbers effects_;
    AssetNumbers abilities_;
    bool broken_ = false;
};

Built BuildAbilityTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                              ObjectHandle effect, const tags::TagDictionary& dictionary,
                              Allocator& allocator, const AssetManager* manager) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator, manager).RunEffect(effect);
}

Built BuildTagEffectTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle table, const tags::TagDictionary& dictionary,
                                Allocator& allocator, const AssetManager* manager) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator, manager).RunTable(table);
}

Built BuildAbilityDefinitionTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                        ObjectHandle definition,
                                        const tags::TagDictionary& dictionary, Allocator& allocator,
                                        const AssetManager* manager) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator, manager)
        .RunDefinition(definition);
}

Built BuildAbilityInputMapTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                      ObjectHandle map, const tags::TagDictionary& dictionary,
                                      Allocator& allocator, const AssetManager* manager) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator, manager).RunInputMap(map);
}

Built BuildAbilityKitTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                 ObjectHandle kit, const tags::TagDictionary& dictionary,
                                 Allocator& allocator, const AssetManager* manager) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator, manager).RunKit(kit);
}

Result<void> ValidateAbilityEffect(ObjectRegistry& assets, const ObjectAccessContext& access,
                                   ObjectHandle effect, const tags::TagDictionary& dictionary,
                                   Array<AbilityEffectIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    AbilityEffectTemplate discarded(dictionary, allocator);
    return AbilityEffectReader(assets, access, dictionary, allocator, out).Read(effect, discarded);
}

Result<void> ValidateTagEffectTable(ObjectRegistry& assets, const ObjectAccessContext& access,
                                    ObjectHandle table, const tags::TagDictionary& dictionary,
                                    Array<TagEffectIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<TagEffectTemplate> discarded(allocator);
    return TagEffectTableReader(assets, access, dictionary, allocator, out).Read(table, discarded);
}

Result<void> ValidateAbilityDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                                       ObjectHandle definition,
                                       const tags::TagDictionary& dictionary,
                                       Array<AbilityDefinitionIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    AbilityDefinitionTemplate discarded(dictionary, allocator);
    return AbilityDefinitionReader(assets, access, dictionary, allocator, out)
        .Read(definition, discarded);
}

Result<void> ValidateAbilityInputMap(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     ObjectHandle map, const tags::TagDictionary& dictionary,
                                     Array<AbilityInputIssue>& out) noexcept {
    Array<AbilityInputTemplate> discarded(out.GetAllocator());
    return AbilityInputMapReader(assets, access, dictionary, out).Read(map, discarded);
}

Result<void> ValidateAbilityKit(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle kit, const tags::TagDictionary& dictionary,
                                Array<AbilityKitIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    AbilityKitTemplate discarded(allocator);
    return AbilityKitReader(assets, access, dictionary, allocator, out).Read(kit, discarded);
}

} // namespace rocks
