#include "AbilityEffectReader.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

namespace {

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize EffectIdTextBytes = 64;

} // namespace

// 뿌리에서 닿는 효과를 차례로 읽는다. 처음 만날 때 번호를 주므로 효과끼리 서로를 가리켜도 끝난다.
class AbilityTemplateBuilder {
public:
    AbilityTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                           const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          found_(allocator), numbers_(allocator) {
    }

    Result<SharedPtr<const AbilityTemplateSet>> Run(ObjectHandle root) noexcept {
        using Built = Result<SharedPtr<const AbilityTemplateSet>>;
        auto made = SharedPtr<AbilityTemplateSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Built::Failure(made.Error());
        }

        if (auto number = NumberOf(root); !number) {
            return Built::Failure(number.Error());
        }

        Array<AbilityEffectTemplate>& effects = made.Value()->effects_;
        for (usize index = 0; index < found_.Size(); ++index) {
            auto effect = effects.TryEmplaceBack(allocator_);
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

        return Built::Success(SharedPtr<const AbilityTemplateSet>(Move(made.Value())));
    }

private:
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
        Array<ObjectHandle> overflow(allocator_);
        AbilityEffectReader reader(assets_, access_, dictionary_, allocator_, issues);
        if (auto read = reader.Read(handle, out, overflow); !read) {
            return read;
        }

        if (auto named = NameEffect(handle, out); !named) {
            return named;
        }

        for (const AbilityEffectIssue& issue : issues) {
            broken_ = true;
            Log::Error(LogAbilities, "Ability Effect ({Asset}): {Problem} ({Part} {Item})",
                       out.name, DescribeAbilityEffectIssue(issue.kind),
                       AbilityEffectPartName(issue.part), issue.item);
        }

        // 효과를 가르는 것은 에셋 id다(ABD4). 패키지의 대표 에셋이 아니면 id가 없다.
        if (out.asset == AssetId{}) {
            broken_ = true;
            Log::Error(LogAbilities, "Ability Effect ({Asset}) is not the main asset of a package",
                       out.name);
        }

        if (auto reserved = out.overflowEffects.TryReserve(overflow.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle next : overflow) {
            auto number = NumberOf(next);
            if (!number) {
                return Result<void>::Failure(number.Error());
            }

            if (auto added = out.overflowEffects.TryPushBack(number.Value()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
    Result<void> NameEffect(ObjectHandle handle, AbilityEffectTemplate& out) noexcept {
        if (auto named = assets_.GetName(access_, handle, out.name); !named) {
            return named;
        }

        if (!out.name.IsEmpty()) {
            return Result<void>::Success();
        }

        StringBuilder<EffectIdTextBytes> text(allocator_);
        if (auto formatted = text.TryAppendFormat("{}", out.asset); !formatted) {
            return formatted;
        }

        return out.name.TryAssign(text.View());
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

Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                        ObjectHandle effect, const tags::TagDictionary& dictionary,
                        Allocator& allocator) noexcept {
    return AbilityTemplateBuilder(assets, access, dictionary, allocator).Run(effect);
}

Result<void> ValidateAbilityEffect(ObjectRegistry& assets, const ObjectAccessContext& access,
                                   ObjectHandle effect, const tags::TagDictionary& dictionary,
                                   Array<AbilityEffectIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    AbilityEffectTemplate discarded(allocator);
    Array<ObjectHandle> overflow(allocator);
    return AbilityEffectReader(assets, access, dictionary, allocator, out)
        .Read(effect, discarded, overflow);
}

} // namespace rocks
