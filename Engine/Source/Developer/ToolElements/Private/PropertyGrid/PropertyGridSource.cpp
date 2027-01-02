#include <ToolElements/PropertyGrid/PropertyGridSource.h>

namespace rocks::ui {

uint32 PropertyGridSource::ChildCount(uint64) const noexcept {
    return 0;
}

uint64 PropertyGridSource::ChildKey(uint64, uint32) const noexcept {
    return 0;
}

Result<SharedPtr<Element>> PropertyGridSource::MakeNameElement(const PropertyGridItem&,
                                                               Allocator&) noexcept {
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
}

Result<SharedPtr<Element>> PropertyGridSource::MakeWholeRowElement(const PropertyGridItem&,
                                                                   Allocator&) noexcept {
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
}

Result<SharedPtr<Element>> PropertyGridSource::MakeNameExtension(const PropertyGridItem&,
                                                                 Allocator&) noexcept {
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
}

Result<SharedPtr<Element>> PropertyGridSource::MakeCategoryHeader(const PropertyGridItem&,
                                                                  Allocator&) noexcept {
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
}

void PropertyGridSource::OnResetToDefault(uint64) noexcept {
}

void PropertyGridSource::OnEditConditionChanged(uint64, bool) noexcept {
}

void PropertyGridSource::OnArrayAdd(uint64) noexcept {
}

void PropertyGridSource::OnArrayClear(uint64) noexcept {
}

void PropertyGridSource::OnArrayInsert(uint64) noexcept {
}

void PropertyGridSource::OnArrayDelete(uint64) noexcept {
}

void PropertyGridSource::OnArrayDuplicate(uint64) noexcept {
}

bool PropertyGridSource::CanArrayDuplicate(uint64) const noexcept {
    return true;
}

void PropertyGridSource::OnCopy(uint64) noexcept {
}

void PropertyGridSource::OnPaste(uint64) noexcept {
}

bool PropertyGridSource::CanCopy(uint64) const noexcept {
    return false;
}

bool PropertyGridSource::CanPaste(uint64) const noexcept {
    return false;
}

bool PropertyGridSource::CanArrayInsert(uint64) const noexcept {
    return true;
}

void PropertyGridSource::OnCopyCategory(uint64) noexcept {
}

void PropertyGridSource::OnPasteCategory(uint64) noexcept {
}

void PropertyGridSource::OnRowFocusLeft(uint64) noexcept {
}

void PropertyGridSource::CustomMenuItems(uint64, MenuBuilder&) noexcept {
}

void PropertyGridSource::OnExpansionChanged(const PropertyGridItem&, bool, bool) noexcept {
}

bool PropertyGridSource::InitialExpansion(const PropertyGridItem&, bool,
                                          bool defaultExpanded) const noexcept {
    return defaultExpanded;
}

bool PropertyGridSource::OffersSections() const noexcept {
    return false;
}

Result<void> PropertyGridSource::ListSections(Array<PropertyGridSection>&) noexcept {
    return Result<void>::Success();
}

bool PropertyGridSource::IsInSection(uint64, StringView) const noexcept {
    return false;
}

Result<void> PropertyGridSource::SelectedSections(Array<String>&) const noexcept {
    return Result<void>::Success();
}

void PropertyGridSource::OnSectionsSelected(Span<const String>) noexcept {
}

} // namespace rocks::ui
