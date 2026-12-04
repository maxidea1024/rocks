#include "NumberSource.h"

#include "NumberRow.h"

namespace rocks::ui::gallery {

NumberSource::NumberSource(const NumberItems& items, GalleryContext& context, bool tree) noexcept
    : items_(items), context_(context), tree_(tree) {
}

uint32 NumberSource::RootCount() const noexcept {
    return static_cast<uint32>(items_.Size());
}

uint64 NumberSource::RootKey(uint32 index) const noexcept {
    return items_.At(index).key;
}

uint32 NumberSource::ChildCount(uint64 parent) const noexcept {
    return tree_ && (parent & NumberChildKeyBit) == 0 ? 1u : 0u;
}

uint64 NumberSource::ChildKey(uint64 parent, uint32) const noexcept {
    return parent | NumberChildKeyBit;
}

Result<SharedPtr<Element>> NumberSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<NumberRow>::TryMake(allocator, allocator, context_, tree_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> NumberSource::BindRow(Element& row, TableItem item) noexcept {
    const Optional<int32> value = items_.ValueOf(item.key);
    if (!value) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return StaticElementCast<NumberRow>(row).Bind(item, *value);
}

} // namespace rocks::ui::gallery
