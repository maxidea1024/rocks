#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontDetailsLayout.h"

#include "FontIssueText.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontEnums.generated.h>
#include <Font/FontValidation.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Controls/TextComboBox.h>

// Docs/Design/Font 17.4·17.6·17.10절.
namespace rocks::editor {

namespace {

namespace font_details_layout_file {

constexpr StringView FontCategory = "Font";
constexpr StringView TypeField = "cacheType";
// 선택지의 차례는 FontCacheType의 값이다.
constexpr StringView TypeOptions[] = {"Prebaked", "OnDemand"};

static_assert(static_cast<uint8>(FontCacheType::Prebaked) == 0 &&
              static_cast<uint8>(FontCacheType::OnDemand) == 1);

Text TypeFieldText(bool isHelp) noexcept {
    const TypeSchema& schema = GeneratedType<Font>::Schema();
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == TypeField) {
            auto text = isHelp ? FieldHelp(schema, field) : FieldDisplayName(schema, field);
            return text ? Move(text.Value()) : Text();
        }
    }

    return Text();
}

Result<void> WarnField(InspectorLayoutBuilder& layout, StringView field,
                       FontIssue::Kind kind) noexcept {
    InspectorFieldEdit edit;
    edit.nameWarning = Text(FontIssueText(kind));
    edit.nameWarningIsError = true;
    return layout.EditField(field, Move(edit));
}

} // namespace font_details_layout_file

} // namespace

using namespace font_details_layout_file;

void FontDetailsLayout::Attach(const EditDocument& document, ObjectHandle font,
                               Delegate<void(FontCacheType)>&& requestType) noexcept {
    document_ = &document;
    font_ = font;
    requestType_ = Move(requestType);
}

void FontDetailsLayout::Detach() noexcept {
    document_ = nullptr;
    requestType_ = {};
    refresh_ = {};
}

InspectorInstanceLayout FontDetailsLayout::MakeLayout() noexcept {
    return {.type = ObjectTypeIdOf<Font>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &FontDetailsLayout::Customize)};
}

FontDetailsLayout::Shown FontDetailsLayout::Read() const noexcept {
    const TransactionHistory& history = document_->History();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), font_);
    const auto read = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    if (!read) {
        return shown_;
    }

    const Font& font = *read.Value();
    return {.type = font.cacheType,
            .isSizeWrong =
                font.defaultSize < MinDefaultFontSize || font.defaultSize > MaxDefaultFontSize,
            // 수가 아닌 값도 잘못이다.
            .isScalingWrong =
                font.cacheType == FontCacheType::Prebaked && !(font.scalingFactor > 0.0f)};
}

void FontDetailsLayout::OnDocumentChanged() const noexcept {
    if (document_ != nullptr && !(Read() == shown_)) {
        refresh_.Request();
    }
}

Result<void> FontDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    if (auto hidden = layout.HideField("compositeFont"); !hidden) {
        return hidden;
    }

    shown_ = document_ != nullptr ? Read() : Shown{};
    Result<void> ready = AddTypeRow(layout);
    if (ready && shown_.isSizeWrong) {
        ready = WarnField(layout, "defaultSize", FontIssue::Kind::DefaultSizeOutOfRange);
    }

    if (ready && shown_.isScalingWrong) {
        ready = WarnField(layout, "scalingFactor", FontIssue::Kind::ScalingNotPositive);
    }

    return ready;
}

Result<void> FontDetailsLayout::AddTypeRow(InspectorLayoutBuilder& layout) noexcept {
    if (auto hidden = layout.HideField(TypeField); !hidden) {
        return hidden;
    }

    // 필드의 행이 없어도 맨 위에 선다.
    if (auto placed = layout.EditCategory(FontCategory, InspectorCategoryPriority::Important);
        !placed) {
        return placed;
    }

    FontDetailsLayout* const self = this;
    InspectorCustomRow row;
    row.tag = TypeField;
    row.name = TypeFieldText(false);
    row.filterText = row.name.Clone();
    row.toolTip = TypeFieldText(true);
    row.editsTargets = true;
    row.makeValue = InspectorRowFactory::CreateRaw(this, &FontDetailsLayout::MakeTypeValue);
    // 되돌리기도 값을 바로 쓰지 않고 바꾸기를 청한다.
    row.reset = Delegate<void()>::CreateLambda(
        [self]() noexcept { self->RequestType(FontCacheType::OnDemand); });
    row.resetVisible = Delegate<bool()>::CreateLambda(
        [self]() noexcept { return self->shown_.type != FontCacheType::OnDemand; });
    return layout.AddCustomRow(FontCategory, Move(row));
}

Result<SharedPtr<ui::Element>> FontDetailsLayout::MakeTypeValue(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return Made::Failure(combo.Error());
    }

    const FontDetailsLayout* const self = this;
    const auto labelOf = [](usize index, bool isHelp) noexcept {
        const EnumSchema& schema = GeneratedType<FontCacheType>::Schema();
        auto text = isHelp ? EnumeratorHelp(schema, index) : EnumeratorDisplayName(schema, index);
        return text ? Move(text.Value()) : Text();
    };
    const auto built = combo.Value()->Initialize(
        {.options = TypeOptions,
         .selected = static_cast<int32>(shown_.type),
         .fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index >= 0) {
                     self->RequestType(static_cast<FontCacheType>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [labelOf](usize index) noexcept { return labelOf(index, false); }),
         .toolTipFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [labelOf](usize index) noexcept { return labelOf(index, true); })});
    return built ? Made::Success(SharedPtr<ui::Element>(combo.Value()))
                 : Made::Failure(built.Error());
}

void FontDetailsLayout::RequestType(FontCacheType type) const noexcept {
    if (document_ == nullptr || type == shown_.type) {
        return;
    }

    // 아직 바뀌지 않았다. 콤보를 지금 종류로 되돌린다.
    refresh_.Request();
    requestType_.ExecuteIfBound(type);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
