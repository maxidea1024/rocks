#include "PipelineStateTable.h"

#include <string.h>

namespace rocks::render {

PipelineStateTable::KeyView::KeyView(const PipelineStateKey& key) noexcept
    : data(key.bytes.Data()), size(key.bytes.Size()), hash(key.hash) {
}

bool PipelineStateTable::KeyView::operator==(const KeyView& other) const noexcept {
    return size == other.size && (size == 0 || memcmp(data, other.data, size) == 0);
}

PipelineStateTable::PipelineStateTable(Allocator& allocator) noexcept
    : allocator_(allocator), records_(allocator), index_(allocator) {
}

Result<const PipelineStateRecord*>
PipelineStateTable::FindOrAdd(const graphics::PipelineDesc& state,
                              PipelineStateKey&& key) noexcept {
    using Outcome = Result<const PipelineStateRecord*>;
    if (const PipelineStateRecord* const* found = index_.Find(KeyView(key)); found != nullptr) {
        return Outcome::Success(*found);
    }

    auto made = UniquePtr<PipelineStateRecord>::TryMake(allocator_, allocator_, Move(key));
    if (!made || !records_.TryEnsureCapacity(records_.Size() + 1)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    PipelineStateRecord* const record = made.Value().Get();
    if (!record->Assign(state) || !index_.Insert(KeyView(record->Key()), record)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    (void)records_.TryPushBack(Move(made.Value()));
    return Outcome::Success(record);
}

} // namespace rocks::render
