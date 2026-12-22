#include "StateTreeLog.h"
#include "StateTreeParameterOverrides.h"

#include <Core/Move.h>
#include <StateTree/StateTreeInstanceData.h>
#include <Tags/TagDictionary.h>

// 상태 태그로 연결 에셋을 바꾸는 표다(UE FStateTreeReferenceOverrides — Docs/Design/StateTree
// 10.11절).
namespace rocks {

Result<void>
StateTreeInstanceData::SetLinkedOverrides(TypeRegistry& types,
                                          Span<const StateTreeLinkedOverride> overrides) noexcept {
    using Done = Result<void>;
    if (template_.Get() == nullptr) {
        return Done::Failure(ErrorCode::NotReady);
    }

    if (host_ != nullptr) {
        return Done::Failure(ErrorCode::InvalidArgument);
    }

    Array<StateTreeLinkedOverrideEntry> entries(allocator_);
    if (auto reserved = entries.TryReserve(overrides.Size()); !reserved) {
        return reserved;
    }

    for (const StateTreeLinkedOverride& item : overrides) {
        StateTreeLinkedOverrideEntry entry;
        entry.stateTag = item.stateTag;
        entry.asset = item.asset;
        if (item.parameters != nullptr) {
            auto values = item.parameters->TryClone(allocator_);
            if (!values) {
                return Done::Failure(values.Error());
            }

            entry.values = Move(values.Value());
        }

        StateTreeParameterOverrides kept(types, allocator_);
        if (auto done = kept.Keep(entry.values, item.parameterOverrides, nullptr); !done) {
            return done;
        }

        for (const Guid& id : kept.HoldingReferences()) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} holds a "
                         "property reference and can't be overridden",
                         template_->AssetName(), item.stateTag.id, id);
        }

        for (const Guid& id : kept.Skipped()) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} is not in "
                         "the given parameters",
                         template_->AssetName(), item.stateTag.id, id);
        }

        if (auto pushed = entries.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    linkedOverrides_ = Move(entries);
    return Done::Success();
}

bool StateTreeInstanceData::FindLinkedOverride(const tags::Tag& tag,
                                               const tags::TagDictionary* dictionary,
                                               StringView assetName,
                                               StateTreeLinkedOverrideEntry*& item) noexcept {
    item = nullptr;
    if (linkedOverrides_.IsEmpty() || tag.id == Guid{}) {
        return true;
    }

    if (dictionary == nullptr) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) needs a tag dictionary to match linked asset overrides "
                   "({Code})",
                   assetName, ErrorCodeName(ErrorCode::NotReady));
        return false;
    }

    for (StateTreeLinkedOverrideEntry& entry : linkedOverrides_) {
        if (entry.stateTag.id != Guid{} &&
            (entry.stateTag == tag ||
             dictionary->Matches(dictionary->FindById(tag.id),
                                 dictionary->FindById(entry.stateTag.id)))) {
            item = &entry;
            break;
        }
    }

    return true;
}

Result<void> StateTreeInstanceData::BuildOverrideParameters(
    StateTreeLinkedOverrideEntry& entry, const SharedPtr<const StateTreeTemplate>& templ) noexcept {
    using Done = Result<void>;
    if (entry.templ.Get() == templ.Get()) {
        return Done::Success();
    }

    Array<Guid> skipped(allocator_);
    auto parameters = StateTreeParameterOverrides::Merge(entry.values, templ->DefaultParameters(),
                                                         skipped, allocator_);
    if (!parameters) {
        return Done::Failure(parameters.Error());
    }

    for (const Guid& id : skipped) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} does not match "
                     "linked asset '{Target}'. The default value is used",
                     template_->AssetName(), entry.stateTag.id, id, templ->AssetName());
    }

    entry.parameters = Move(parameters.Value());
    entry.templ = templ;
    return Done::Success();
}

} // namespace rocks
