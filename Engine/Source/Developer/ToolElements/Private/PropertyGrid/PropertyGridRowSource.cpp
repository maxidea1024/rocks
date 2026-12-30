#include "PropertyGridRowSource.h"

#include "PropertyGridAdvancedRow.h"
#include "PropertyGridCategoryRow.h"
#include "PropertyGridPropertyRow.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

PropertyGrid::RowSource::RowSource(PropertyGrid& grid) noexcept : grid_(grid) {
}

uint32 PropertyGrid::RowSource::RootCount() const noexcept {
    return static_cast<uint32>(grid_.visibleRoots_.Size());
}

uint64 PropertyGrid::RowSource::RootKey(uint32 index) const noexcept {
    return grid_.visibleRoots_[index];
}

uint32 PropertyGrid::RowSource::ChildCount(uint64 parent) const noexcept {
    const Node* node = grid_.FindNode(parent);
    return node ? static_cast<uint32>(node->children.Size()) : 0;
}

uint64 PropertyGrid::RowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const Node* node = grid_.FindNode(parent);
    return node && index < node->children.Size() ? node->children[index] : 0;
}

uint32 PropertyGrid::RowSource::RowKind(const TableItem& item) const noexcept {
    const Node* node = grid_.FindNode(item.key);
    if (!node || node->advancedToggle) {
        return static_cast<uint32>(PropertyGridRowKind::Advanced);
    }

    return static_cast<uint32>(node->item.kind == PropertyGridItemKind::Category
                                   ? PropertyGridRowKind::Category
                                   : PropertyGridRowKind::Property);
}

Result<SharedPtr<Element>> PropertyGrid::RowSource::CreateRow(Allocator& allocator) noexcept {
    return CreateRowOfKind(static_cast<uint32>(PropertyGridRowKind::Property), allocator);
}

Result<SharedPtr<Element>> PropertyGrid::RowSource::CreateRowOfKind(uint32 kind,
                                                                    Allocator& allocator) noexcept {
    const auto make = [&allocator]<typename T>() noexcept -> Result<SharedPtr<Element>> {
        auto row = SharedPtr<T>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(row.Value())
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    };
    switch (static_cast<PropertyGridRowKind>(kind)) {
    case PropertyGridRowKind::Category:
        return make.template operator()<PropertyGridCategoryRow>();
    case PropertyGridRowKind::Advanced:
        return make.template operator()<PropertyGridAdvancedRow>();
    case PropertyGridRowKind::Property:
        break;
    }

    return make.template operator()<PropertyGridPropertyRow>();
}

Result<void> PropertyGrid::RowSource::BindRow(Element& row, TableItem item) noexcept {
    const Node* node = grid_.FindNode(item.key);
    if (!node) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto bound = StaticElementCast<PropertyGridRow>(row).Bind(grid_, *node, item);
    if (!bound) {
        Log::Warning(LogToolElements, "A property grid row could not be built: {Error}",
                     ErrorCodeName(bound.Error()));
    }

    return bound;
}

void PropertyGrid::RowSource::ReleaseRow(Element& row, TableItem) noexcept {
    // 반납 행 안의 초점은 지운다(다음 항목으로 다시 쓰일 때 엉뚱한 값 칸에 초점이 남지 않게).
    if (Application* app = Application::Find(row)) {
        app->ReleaseInputForSubtree(row);
    }

    StaticElementCast<PropertyGridRow>(row).Unbind();
}

} // namespace rocks::ui
