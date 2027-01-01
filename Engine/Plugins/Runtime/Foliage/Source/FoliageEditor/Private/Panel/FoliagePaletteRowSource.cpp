#include "FoliagePaletteRowSource.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePaletteEntry.h"
#include "FoliagePaletteRow.h"
#include "FoliagePaletteTile.h"
#include "FoliagePaletteViews.h"

namespace rocks {

namespace {

template <class Entry>
Result<SharedPtr<ui::Element>> MakePaletteEntry(Allocator& allocator,
                                                FoliagePaletteViews& views) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto entry = SharedPtr<Entry>::TryMake(allocator, allocator, views);
    if (!entry) {
        return Made::Failure(entry.Error());
    }

    auto ready = entry.Value()->Initialize();
    return ready ? Made::Success(entry.Value()) : Made::Failure(ready.Error());
}

} // namespace

uint32 FoliagePaletteRowSource::RootCount() const noexcept {
    return static_cast<uint32>(views_.Items().Shown().Size());
}

uint64 FoliagePaletteRowSource::RootKey(uint32 index) const noexcept {
    return views_.Items().Shown()[index].key;
}

Optional<uint32> FoliagePaletteRowSource::FindRootIndex(uint64 key) const noexcept {
    const Span<const FoliagePaletteItem> items = views_.Items().Shown();
    for (uint32 index = 0; index < items.Size(); ++index) {
        if (items[index].key == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> FoliagePaletteRowSource::CreateRow(Allocator& allocator) noexcept {
    return shape_ == Shape::Row ? MakePaletteEntry<FoliagePaletteRow>(allocator, views_)
                                : MakePaletteEntry<FoliagePaletteTile>(allocator, views_);
}

Result<void> FoliagePaletteRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<FoliagePaletteEntry&>(row).Bind(item);
}

void FoliagePaletteRowSource::SetRowSelected(ui::Element& row, ui::TableItem item,
                                             bool selected) noexcept {
    (void)item;
    static_cast<FoliagePaletteEntry&>(row).SetSelected(selected);
}

void FoliagePaletteRowSource::ReleaseRow(ui::Element& row, ui::TableItem item) noexcept {
    (void)item;
    static_cast<FoliagePaletteEntry&>(row).Release();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
