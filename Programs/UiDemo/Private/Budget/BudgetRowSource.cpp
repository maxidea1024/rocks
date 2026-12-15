#include "BudgetRowSource.h"
#include "BudgetScene.h"

#include <Core/Text/StringBuilder.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::budget {

namespace {

// 루트 키 간격이다(자식 키가 루트 키 + 1–9에 들어간다).
constexpr uint64 BudgetRootKeyStride = 16;
constexpr uint32 BudgetRowsPerRoot = BudgetTreeChildren + 1;

} // namespace

BudgetRowSource::BudgetRowSource(Allocator& allocator, FontText& font, uint32 items,
                                 bool tree) noexcept
    : allocator_(allocator), font_(font), roots_(tree ? items / BudgetRowsPerRoot : items),
      tree_(tree) {
}

uint32 BudgetRowSource::RootCount() const noexcept {
    return roots_;
}

uint64 BudgetRowSource::RootKey(uint32 index) const noexcept {
    return (static_cast<uint64>(index) + 1) * BudgetRootKeyStride;
}

uint32 BudgetRowSource::ChildCount(uint64 parent) const noexcept {
    return tree_ && parent % BudgetRootKeyStride == 0 ? BudgetTreeChildren : 0;
}

uint64 BudgetRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return parent + index + 1;
}

Result<SharedPtr<Element>> BudgetRowSource::CreateRow(Allocator& allocator) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    return Result<SharedPtr<Element>>::Success(label.Value());
}

Result<void> BudgetRowSource::BindRow(Element& row, TableItem item) noexcept {
    StringBuilder<> text(allocator_);
    if (auto written = text.TryAppendFormat("Item {}", item.key); !written) {
        return written;
    }

    return font_.SetText(StaticElementCast<TextLabel>(row), text.View(), BudgetFont);
}

} // namespace rocks::ui::budget
