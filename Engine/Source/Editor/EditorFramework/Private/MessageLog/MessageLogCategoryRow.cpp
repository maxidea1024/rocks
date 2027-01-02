#include "MessageLogCategoryRow.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 글 둘레 여백이다.
constexpr float CategoryRowPadding = 4.0f;
constexpr TextLiteral CategoryCountText = Loc("Shell.MessageLog.CategoryCount", "{Name} ({Count})");

} // namespace

MessageLogCategoryRow::MessageLogCategoryRow(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MessageLogCategoryRow::~MessageLogCategoryRow() noexcept = default;

Result<void> MessageLogCategoryRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetClipToBounds(true);
    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    name_ = label.Value();
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> MessageLogCategoryRow::Bind(ui::TableItem item, const Text& name,
                                         usize messageCount) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Text shown =
        messageCount == 0
            ? name.Clone()
            : Text::Format(CategoryCountText,
                           {{"Name", name.Clone()}, {"Count", static_cast<uint64>(messageCount)}});
    auto bound = ui::BindPlainLabel(*name_, shaper_, shown, ui::NormalFontSize);
    if (!bound) {
        Log::Warning(LogEditorFramework,
                     "Message Log category row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

Vec2 MessageLogCategoryRow::ComputeDesiredSize(float) const noexcept {
    return {0, MessageLogCategoryRowHeight};
}

Result<void> MessageLogCategoryRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float height = name_->GetDesiredSize().y;
    const float width = geometry.size.x - 2 * CategoryRowPadding;
    return name_->ArrangeIfNeeded(geometry.MakeChild(
        {width > 0 ? width : 0.0f, height},
        {1, 0, 0, 1, CategoryRowPadding, (geometry.size.y - height) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
