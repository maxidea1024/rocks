#include "MaterialPalette.h"

#include "EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphPalette.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialPaletteCategoryLabel =
    Loc("MaterialEditor.Palette.Category", "Category:");
constexpr TextLiteral MaterialPaletteCategoryNames[] = {
    Loc("MaterialEditor.Palette.All", "All"),
    Loc("MaterialEditor.Palette.Expressions", "Expressions"),
    Loc("MaterialEditor.Palette.Functions", "Functions"),
};
constexpr StringView MaterialPaletteCategoryKeys[] = {"All", "Expressions", "Functions"};
constexpr usize MaterialPaletteCategoryCount = 3;
static_assert(sizeof(MaterialPaletteCategoryNames) / sizeof(TextLiteral) ==
              MaterialPaletteCategoryCount);

// 탭 가장자리에서 내용까지와 줄 사이 간격이다(논리 px).
constexpr float MaterialPaletteInset = 4.0f;
constexpr float MaterialPaletteGap = 4.0f;
constexpr float MaterialPaletteLabelGap = 6.0f;

} // namespace

MaterialPalette::MaterialPalette(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), expressions_(allocator),
      functions_(allocator) {
}

MaterialPalette::~MaterialPalette() noexcept = default;

Result<void> MaterialPalette::Initialize() noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto palette = SharedPtr<GraphPalette>::TryMake(allocator_, allocator_, shaper_);
    if (!column || !row || !palette) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = palette.Value()->Initialize();
    if (ready) {
        ready = BuildCategoryRow(*row.Value());
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(row.Value(), {.after = MaterialPaletteGap});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(palette.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (!ready) {
        combo_.Reset();
        return ready;
    }

    palette_ = palette.Value();
    column_ = column.Value();
    return Result<void>::Success();
}

Result<void> MaterialPalette::BuildCategoryRow(ui::StackPanel& row) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(MaterialPaletteCategoryLabel),
                                    ui::NormalFontSize);
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    auto ready = combo.Value()->Initialize(
        {.options = MaterialPaletteCategoryKeys,
         .selected = static_cast<int32>(category_),
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [this](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index < 0 || index >= static_cast<int32>(MaterialPaletteCategoryCount)) {
                     return;
                 }

                 category_ = static_cast<MaterialPaletteCategory>(index);
                 if (auto shown = Show(); !shown) {
                     Log::Warning(LogEditorMaterial,
                                  "The material palette could not list its nodes ({Error})",
                                  ErrorCodeName(shown.Error()));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
             return index < MaterialPaletteCategoryCount ? Text(MaterialPaletteCategoryNames[index])
                                                         : Text();
         })});
    if (ready) {
        ready = row.TryAddSlot(label.Value(), {.after = MaterialPaletteLabelGap,
                                               .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Center;
        ready = row.TryAddSlot(combo.Value(), slot);
    }

    if (ready) {
        combo_ = combo.Value();
    }

    return ready;
}

Result<void>
MaterialPalette::SetExpressions(Span<const nodegraph::GraphActionEntry> entries) noexcept {
    if (!palette_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    expressions_.Clear();
    const Result<void> copied = expressions_.TryAppend(entries);
    // 복사하지 못했으면 이 묶음을 빼고 보인다(앞 글을 가리키는 항목을 남기지 않는다).
    const Result<void> shown = Show();
    return !copied ? Result<void>::Failure(copied.Error())
           : shown ? Result<void>::Success()
                   : Result<void>::Failure(shown.Error());
}

Result<void>
MaterialPalette::SetFunctions(Span<const nodegraph::GraphActionEntry> entries) noexcept {
    if (!palette_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    functions_.Clear();
    const Result<void> copied = functions_.TryAppend(entries);
    const Result<void> shown = Show();
    return !copied ? Result<void>::Failure(copied.Error())
           : shown ? Result<void>::Success()
                   : Result<void>::Failure(shown.Error());
}

Result<void> MaterialPalette::SetCategory(MaterialPaletteCategory category) noexcept {
    if (!palette_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 콤보의 알림이 목록을 바꾼다.
    return combo_->Select(static_cast<int32>(category));
}

Result<void> MaterialPalette::Show() noexcept {
    if (category_ == MaterialPaletteCategory::Expressions) {
        return palette_->SetEntries(expressions_.View());
    }

    if (category_ == MaterialPaletteCategory::Functions) {
        return palette_->SetEntries(functions_.View());
    }

    Array<nodegraph::GraphActionEntry> all(allocator_);
    auto collected = all.TryReserve(expressions_.Size() + functions_.Size());
    if (collected) {
        collected = all.TryAppend(expressions_.View());
    }

    if (collected) {
        collected = all.TryAppend(functions_.View());
    }

    if (!collected) {
        (void)palette_->SetEntries({});
        return collected;
    }

    // 두 묶음을 이은 차례가 모은 순서다.
    for (usize index = 0; index < all.Size(); ++index) {
        all[index].order = static_cast<uint32>(index);
    }

    return palette_->SetEntries(all.View());
}

SharedPtr<ui::Element> MaterialPalette::FocusDelegate() const noexcept {
    return palette_ ? palette_->FocusDelegate() : SharedPtr<ui::Element>();
}

Vec2 MaterialPalette::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 content = column_ ? column_->ComputeDesiredSize(scale) : Vec2{};
    return {content.x + MaterialPaletteInset * 2, content.y + MaterialPaletteInset * 2};
}

Result<void> MaterialPalette::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    const Vec2 size{math::Max(0.0f, geometry.size.x - MaterialPaletteInset * 2),
                    math::Max(0.0f, geometry.size.y - MaterialPaletteInset * 2)};
    return column_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, MaterialPaletteInset, MaterialPaletteInset}, {}, {}));
}

} // namespace rocks::editor
