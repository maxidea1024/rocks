#include "AbilityInputMapReader.h"

#include "BrokenAssetReference.h"

#include <Abilities/AbilityInputEntry.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilityInputMap.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

namespace rocks {

Result<void> AbilityInputMapReader::Read(ObjectHandle map,
                                         Array<AbilityInputTemplate>& out) noexcept {
    auto borrowed = assets_.Resolve<AbilityInputMap>(access_, map);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    asset_ = data.Value()->Id();
    const StructRefArray<AbilityInputEntry>& entries = data.Value()->entries;
    for (usize index = 0; index < entries.Size(); ++index) {
        entry_ = static_cast<uint32>(index);
        if (auto read = ReadEntry(entries[index], out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityInputMapReader::ReadEntry(const AbilityInputEntry& source,
                                              Array<AbilityInputTemplate>& out) noexcept {
    const usize before = issues_.Size();
    AbilityInputTemplate entry;
    if (auto read = ReadAction(source.action.Handle(), entry); !read) {
        return read;
    }

    entry.tag = tags::Resolve(dictionary_, source.inputTag);
    if (!entry.tag.IsValid()) {
        if (auto added = Add(source.inputTag == tags::Tag{} ? Kind::MissingTag : Kind::UnknownTag);
            !added) {
            return added;
        }
    }

    if (issues_.Size() != before) {
        return Result<void>::Success();
    }

    for (const AbilityInputTemplate& earlier : out) {
        if (earlier.action == entry.action && earlier.tag == entry.tag) {
            return Add(Kind::RepeatedEntry);
        }
    }

    return out.TryPushBack(entry);
}

Result<void> AbilityInputMapReader::ReadAction(ObjectHandle action,
                                               AbilityInputTemplate& out) noexcept {
    if (action.IsNull()) {
        return Add(Kind::UnreadableAction);
    }

    auto borrowed = assets_.Resolve<input::InputAction>(access_, action);
    if (!borrowed) {
        return detail::IsBrokenReference(borrowed.Error())
                   ? Add(Kind::UnreadableAction)
                   : Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    out.action = data.Value()->EffectiveId();
    return out.action == Guid{} ? Add(Kind::ActionWithoutId) : Result<void>::Success();
}

} // namespace rocks
