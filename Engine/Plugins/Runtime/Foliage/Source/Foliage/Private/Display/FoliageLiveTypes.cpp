// 편집하는 타입의 값(Docs/Design/Foliage 11.10절).
#include "FoliageLiveTypes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/Display/FoliageTypeSource.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

#include "../FoliageLog.h"

namespace rocks {

void FoliageLiveTypes::SetSource(FoliageTypeSource* source) noexcept {
    source_ = source;
    (void)Changed({});
}

bool FoliageLiveTypes::Changed(Span<const AssetId> types) noexcept {
    bool isAny = false;
    for (Entry& entry : entries_) {
        bool isListed = types.IsEmpty();
        for (usize index = 0; index < types.Size() && !isListed; ++index) {
            isListed = types[index] == entry.type;
        }

        entry.isStale = entry.isStale || isListed;
        isAny = isAny || isListed;
    }

    return isAny;
}

SharedPtr<const FoliageTypeValues> FoliageLiveTypes::Find(const AssetId& type) noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return entry.values;
        }
    }

    Entry entry;
    entry.type = type;
    Read(entry);
    SharedPtr<const FoliageTypeValues> values = entry.values;
    // 적어 두지 못하면 저장된 값만 보인다. 뒤의 편집을 알 길이 없기 때문이다.
    return entries_.TryPushBack(Move(entry)) ? values : SharedPtr<const FoliageTypeValues>();
}

bool FoliageLiveTypes::Update(Array<AssetId>& changed) noexcept {
    changed.Clear();
    if (!changed.TryReserve(entries_.Size())) {
        return false;
    }

    for (Entry& entry : entries_) {
        if (!entry.isStale) {
            continue;
        }

        const SharedPtr<const FoliageTypeValues> before = entry.values;
        entry.isStale = false;
        Read(entry);
        if (entry.values.Get() != before.Get()) {
            (void)changed.TryPushBack(entry.type);
        }
    }

    return true;
}

void FoliageLiveTypes::Read(Entry& entry) noexcept {
    FoliageTypeReadFailure failure{ErrorCode::NotFound, "it could not be read"};
    SharedPtr<FoliageTypeValues> values;
    Result<bool> read = Result<bool>::Success(false);
    if (source_ != nullptr) {
        read = source_->Read(entry.type,
                             FoliageTypeSource::Visitor::CreateLambda(
                                 [&](ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle type) noexcept {
                                     values = FoliageTypeValues::TryReadObject({registry, access},
                                                                               type, failure);
                                 }));
    }

    if (read && !read.Value()) {
        entry.values = {};
        entry.problem = {};
        return;
    }

    if (values) {
        entry.problem = {};
        // 보이는 것이 같으면 앞의 사본을 둔다. 묶음을 다시 만들지 않는다.
        if (!entry.values || !entry.values->IsSame(*values)) {
            entry.values = Move(values);
        }

        return;
    }

    if (!read) {
        failure.error = read.Error();
    }

    if (entry.problem != failure.reason) {
        entry.problem = failure.reason;
        Log::Warning(foliage::LogFoliage,
                     "The open foliage type {Asset} keeps its earlier look: {Reason} ({Error})",
                     entry.type, failure.reason, ErrorCodeName(failure.error));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
