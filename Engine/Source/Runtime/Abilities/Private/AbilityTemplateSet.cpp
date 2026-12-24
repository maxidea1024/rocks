#include "AbilityDefinitionReader.h"
#include "AbilityEffectReader.h"
#include "TagEffectTableReader.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityTemplateSet.h>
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

} // namespace

// 뿌리에서 닿는 효과를 차례로 읽는다. 처음 만날 때 번호를 주므로 효과끼리 서로를 가리켜도 끝난다.
class AbilityTemplateBuilder {
public:
    AbilityTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                           const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          found_(allocator), numbers_(allocator) {
    }

    // 뿌리 효과가 effect인 사본이다.
    Built RunEffect(ObjectHandle effect) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        auto number = NumberOf(effect);
        return number ? ReadEffects(Move(made.Value())) : Built::Failure(number.Error());
    }

    // 태그 효과 테이블 table의 사본이다.
    Built RunTable(ObjectHandle table) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        auto read = ReadTable(table, made.Value()->tagEffects_);
        return read ? ReadEffects(Move(made.Value())) : Built::Failure(read.Error());
    }

    // 능력 정의 definition의 사본이다.
    Built RunDefinition(ObjectHandle definition) noexcept {
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, dictionary_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        AbilityDefinitionTemplate& out = made.Value()->ability_.Emplace(dictionary_, allocator_);
        auto read = ReadDefinition(definition, out);
        return read ? ReadEffects(Move(made.Value())) : Built::Failure(read.Error());
    }

private:
    // 번호를 준 효과와 거기서 닿는 효과를 모두 읽는다.
    Built ReadEffects(SharedPtr<AbilityTemplateSet> made) noexcept {
        Array<AbilityEffectTemplate>& effects = made->effects_;
        for (usize index = 0; index < found_.Size(); ++index) {
            auto effect = effects.TryEmplaceBack(dictionary_, allocator_);
            if (!effect) {
                return Built::Failure(effect.Error());
            }

            if (auto read = ReadEffect(found_[index], *effect.Value()); !read) {
                return Built::Failure(read.Error());
            }
        }

        if (broken_) {
            return Built::Failure(ErrorCode::InvalidArgument);
        }

        return Built::Success(SharedPtr<const AbilityTemplateSet>(Move(made)));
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
        if (auto numbered = NumberAll(reader.Linked(), numbers); !numbered) {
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
        if (auto numbered = NumberAll(reader.Linked(), numbers); !numbered) {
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

    Result<uint32> NumberOf(ObjectHandle effect) noexcept {
        if (const uint32* const known = numbers_.Find(effect); known != nullptr) {
            return Result<uint32>::Success(*known);
        }

        const uint32 number = static_cast<uint32>(found_.Size());
        if (auto added = found_.TryPushBack(effect); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        if (auto added = numbers_.Insert(effect, number); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(number);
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

        return NumberLinks(reader.Linked(), out);
    }

    // linked의 효과마다 이 묶음의 번호를 out 끝에 더한다.
    Result<void> NumberAll(Span<const ObjectHandle> linked, Array<uint32>& out) noexcept {
        if (auto reserved = out.TryReserve(linked.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle effect : linked) {
            auto number = NumberOf(effect);
            if (!number) {
                return Result<void>::Failure(number.Error());
            }

            (void)out.TryPushBack(number.Value());
        }

        return Result<void>::Success();
    }

    // linked 안의 자리로 적힌 효과를 이 묶음의 번호로 바꾼다.
    Result<void> NumberLinks(Span<const ObjectHandle> linked, AbilityEffectTemplate& out) noexcept {
        Array<uint32> numbers(allocator_);
        if (auto numbered = NumberAll(linked, numbers); !numbered) {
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

    // 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
    Result<void> ReadName(ObjectHandle handle, AssetId asset, String& out) noexcept {
        if (auto named = assets_.GetName(access_, handle, out); !named) {
            return named;
        }

        if (!out.IsEmpty()) {
            return Result<void>::Success();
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
    // 번호 순서의 효과다.
    Array<ObjectHandle> found_;
    HashMap<ObjectHandle, uint32> numbers_;
    bool broken_ = false;
};

Built BuildAbilityTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                              ObjectHandle effect, const tags::TagDictionary& dictionary,
                              Allocator& allocator) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator).RunEffect(effect);
}

Built BuildTagEffectTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle table, const tags::TagDictionary& dictionary,
                                Allocator& allocator) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator).RunTable(table);
}

Built BuildAbilityDefinitionTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                        ObjectHandle definition,
                                        const tags::TagDictionary& dictionary,
                                        Allocator& allocator) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator).RunDefinition(definition);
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

} // namespace rocks
