#include "TranslationListRow.h"

#include "TranslationPanelText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Platform/Fatal.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 안 좌우 여백이다(헤더 글자와 맞춘다).
constexpr float ListCellPadding = 6.0f;
constexpr Vec2 ListIconSize{16.0f, 16.0f};

struct StateLook {
    ui::VectorImageKey icon;
    ui::ThemeSlot color;
};

StateLook LookOf(TextSourceState state) noexcept {
    switch (state) {
    case TextSourceState::Translated:
        return {ui::icons::MenuCheck, ui::ThemeSlot::Success};
    case TextSourceState::Reviewed:
        return {ui::icons::Success, ui::ThemeSlot::Success};
    case TextSourceState::NeedsReview:
    case TextSourceState::Unaccepted:
        return {ui::icons::Warning, ui::ThemeSlot::Warning};
    case TextSourceState::Stale:
        return {ui::icons::Refresh, ui::ThemeSlot::Warning};
    case TextSourceState::New:
        return {ui::icons::RadioOff, ui::ThemeSlot::White25};
    case TextSourceState::Rejected:
        return {ui::icons::Error, ui::ThemeSlot::Error};
    }

    platform::Fatal("TranslationListRow: unknown state");
}

// 여러 줄 글을 한 줄로 만든다. 줄바꿈과 탭이 이어진 자리는 빈칸 하나다.
Result<void> AssignSingleLine(String& out, StringView text) noexcept {
    out.Clear();
    usize start = 0;
    bool pending = false;
    for (usize at = 0; at <= text.ByteCount(); ++at) {
        const bool atEnd = at == text.ByteCount();
        const char unit = atEnd ? '\n' : text.Data()[at];
        if (unit != '\n' && unit != '\r' && unit != '\t') {
            continue;
        }

        if (at > start) {
            Result<void> added =
                pending ? out.TryAppend(StringView(" ", 1)) : Result<void>::Success();
            if (added) {
                added = out.TryAppend(StringView(text.Data() + start, at - start));
            }

            if (!added) {
                return added;
            }

            pending = false;
        }

        pending = true;
        start = at + 1;
    }

    return Result<void>::Success();
}

} // namespace

TranslationListRow::TranslationListRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       SharedPtr<ui::HeaderRow> header) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), header_(Move(header)) {
}

TranslationListRow::~TranslationListRow() noexcept = default;

Result<void> TranslationListRow::Initialize() noexcept {
    if (icon_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    // 좁은 칸에서 잘린 글이 온전한 글로 읽히지 않게 한다.
    auto marker = ui::MakeEllipsisMarker(allocator_, shaper_, ui::NormalFontSize);
    if (!icon || !marker) {
        return Result<void>::Failure(!marker ? marker.Error() : ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(ListIconSize);
    if (auto added = TryAddChild(icon.Value()); !added) {
        return added;
    }

    icon_ = icon.Value();
    for (SharedPtr<ui::TextLabel>& cell : cells_) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 누르기는 목록이 받는다.
        label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        label.Value()->SetClipToBounds(true);
        label.Value()->SetEllipsisMarker(marker.Value());
        label.Value()->SetOverflow(ui::TextOverflow::End);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        cell = label.Value();
    }

    return Result<void>::Success();
}

Result<void> TranslationListRow::Bind(const Content& content) noexcept {
    auto bound = BindState(content.state, content.draft);
    if (bound) {
        bound = BindCell(TranslationColumn::Key, content.key);
    }

    if (bound) {
        bound = BindCell(TranslationColumn::Source, content.source);
    }

    if (bound) {
        bound = BindCell(TranslationColumn::Translation, content.translation);
    }

    InvalidateArrangement();
    return bound;
}

Result<void> TranslationListRow::BindState(TextSourceState state, bool draft) noexcept {
    const StateLook look =
        draft ? StateLook{ui::icons::Edit, ui::ThemeSlot::Foreground} : LookOf(state);
    draft_ = draft;
    if (auto set = icon_->SetStyleBrush(ui::StyleBrush::Svg(look.icon, ListIconSize, look.color));
        !set) {
        return set;
    }

    return ui::SetTextToolTip(*icon_, allocator_, shaper_,
                              draft
                                  ? Text(Loc("TranslationEditor.State.Draft", "Edited, not saved"))
                                  : TranslationStateText(state));
}

Result<void> TranslationListRow::BindCell(TranslationColumn column, StringView text) noexcept {
    ui::TextLabel& label = *cells_[static_cast<usize>(column) - 1];
    String line(allocator_);
    if (auto made = AssignSingleLine(line, text); !made) {
        return made;
    }

    return ui::BindPlainLabel(label, shaper_, Text::FromValue(line.View()), ui::NormalFontSize);
}

StringView TranslationListRow::CellText(TranslationColumn column) const noexcept {
    return column == TranslationColumn::State ? StringView()
                                              : cells_[static_cast<usize>(column) - 1]->GetText();
}

Vec2 TranslationListRow::ComputeDesiredSize(float) const noexcept {
    return {0, TranslationListRowHeight};
}

Result<void> TranslationListRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!icon_) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout state =
        header_->ColumnLayout(static_cast<usize>(TranslationColumn::State));
    const Vec2 iconSize = state.visible ? ListIconSize : Vec2{};
    const float iconLeft = state.x + (state.width - iconSize.x) * 0.5f;
    const float iconTop = (geometry.size.y - iconSize.y) * 0.5f;
    auto arranged = icon_->ArrangeIfNeeded(
        geometry.MakeChild(iconSize, {1, 0, 0, 1, iconLeft, iconTop}, {}, {}));
    for (usize index = 0; arranged && index < TextColumnCount; ++index) {
        const ui::HeaderColumnLayout place = header_->ColumnLayout(index + 1);
        ui::TextLabel& label = *cells_[index];
        const float height = label.GetDesiredSize().y;
        const float width =
            place.visible ? math::Max(place.width - ListCellPadding * 2.0f, 0.0f) : 0.0f;
        const float top = (geometry.size.y - height) * 0.5f;
        arranged = label.ArrangeIfNeeded(geometry.MakeChild(
            {width, height}, {1, 0, 0, 1, place.x + ListCellPadding, top}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::editor
