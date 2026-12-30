#include "MessageLogMessageRow.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/ListRowColors.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 행 안 여백과 칸 사이 간격이다(Projects 행과 같은 칸 간격).
constexpr float MessageRowPadding = 8.0f;
constexpr float MessageRowCellGap = 8.0f;
// 위치 글 폭의 상한(행 폭에 대한 몫)이다 — 긴 경로가 메시지를 밀어내지 않는다.
constexpr float MessageRowLocationShare = 0.4f;
// 올린 행·번갈이 행 바탕의 불투명도다(Projects 행과 같다).
constexpr float MessageHoveredRowOpacity = 0.45f;
constexpr float MessageAlternateRowOpacity = 0.65f;

ui::ThemeSlot MessageSeveritySlot(MessageLogSeverity severity) noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        return ui::ThemeSlot::Error;
    case MessageLogSeverity::Warning:
        return ui::ThemeSlot::Warning;
    case MessageLogSeverity::Info:
        return ui::ThemeSlot::Foreground;
    }
}

ui::VectorImageKey MessageSeverityIcon(MessageLogSeverity severity) noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        return ui::icons::Error;
    case MessageLogSeverity::Warning:
        return ui::icons::Warning;
    case MessageLogSeverity::Info:
        return ui::icons::Info;
    }
}

// 경로의 마지막 이름이다(`/`·`\` 뒤).
StringView MessageFileName(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/' && path.Data()[start - 1] != '\\') {
        --start;
    }

    return StringView(path.Data() + start, path.ByteCount() - start);
}

Result<void> PlaceMessageCell(ui::TextLabel& label, const ui::Geometry& row, float x,
                              float width) noexcept {
    const float height = label.GetDesiredSize().y;
    const float top = (row.size.y - height) * 0.5f;
    return label.ArrangeIfNeeded(
        row.MakeChild({width > 0 ? width : 0.0f, height}, {1, 0, 0, 1, x, top}, {}, {}));
}

} // namespace

MessageLogMessageRow::MessageLogMessageRow(Allocator& allocator,
                                           SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MessageLogMessageRow::~MessageLogMessageRow() noexcept = default;

Result<void> MessageLogMessageRow::Initialize(OpenHandler&& onOpen) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    SharedPtr<ui::TextLabel>* labels[] = {&code_, &text_, &location_};
    for (SharedPtr<ui::TextLabel>* slot : labels) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 메시지와 위치 글은 툴팁(잘린 글 전체, 전체 경로)을 받는다. 누르기는 행이 받는다(글은
        // 처리하지 않아 올라온다).
        if (slot == &code_) {
            label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        }

        if (slot == &text_) {
            if (auto cut =
                    ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize);
                !cut) {
                return cut;
            }
        }

        label.Value()->SetClipToBounds(true);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        *slot = label.Value();
    }

    code_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    location_->SetColor(ListRowAccentColor(selected_));
    onOpen_ = Move(onOpen);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> MessageLogMessageRow::Bind(ui::TableItem item,
                                        const MessageLogMessageView& message) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    severity_ = message.severity;
    hasLocation_ = message.location.HasText();
    StringBuilder<256> location(allocator_);
    Result<void> bound = Result<void>::Success();
    if (!message.location.name.IsEmpty()) {
        bound = location.TryAppend(message.location.name);
    } else if (hasLocation_) {
        const StringView name = MessageFileName(message.location.path);
        bound = message.location.line == 0
                    ? location.TryAppend(name)
                    : location.TryAppendFormat(
                          "{}:{}:{}", name, message.location.line,
                          message.location.column == 0 ? 1u : message.location.column);
    }

    if (bound) {
        bound =
            ui::BindPlainLabel(*code_, shaper_, Text::FromValue(message.code), ui::NormalFontSize);
    }

    if (bound) {
        bound =
            ui::BindPlainLabel(*text_, shaper_, Text::FromValue(message.text), ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::BindPlainLabel(*location_, shaper_, Text::FromValue(location.View()),
                                   ui::NormalFontSize);
    }

    if (bound && hasLocation_) {
        bound =
            ui::SetTextToolTip(*location_, allocator_, shaper_,
                               Text::FromValue(message.location.HasPath() ? message.location.path
                                                                          : message.location.name));
    }

    if (!bound) {
        Log::Warning(LogEditorFramework, "Message Log row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

void MessageLogMessageRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        if (initialized_) {
            location_->SetColor(ListRowAccentColor(selected_));
        }

        InvalidatePaint();
    }
}

Vec2 MessageLogMessageRow::ComputeDesiredSize(float) const noexcept {
    return {0, MessageLogMessageRowHeight};
}

Result<void> MessageLogMessageRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 아이콘(16) · 코드 · 메시지(남는 폭) · 위치(오른쪽 끝, 폭 상한).
    const float right = geometry.size.x - MessageRowPadding;
    const float codeX = MessageRowPadding + ui::icons::Icon16.x + MessageRowCellGap;
    const float codeWidth = code_->GetDesiredSize().x;
    const float textX = codeWidth > 0 ? codeX + codeWidth + MessageRowCellGap : codeX;
    const float locationWidth = hasLocation_ ? math::Min(location_->GetDesiredSize().x,
                                                         geometry.size.x * MessageRowLocationShare)
                                             : 0.0f;
    const float locationX = right - locationWidth;
    const float textWidth = (hasLocation_ ? locationX - MessageRowCellGap : right) - textX;
    auto arranged = PlaceMessageCell(*code_, geometry, codeX, codeWidth);
    if (arranged) {
        arranged = PlaceMessageCell(*text_, geometry, textX, textWidth);
    }

    if (arranged) {
        arranged = PlaceMessageCell(*location_, geometry, locationX, locationWidth);
    }

    return arranged;
}

Result<void> MessageLogMessageRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    bool hasBackground = true;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = MessageHoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = MessageAlternateRowOpacity;
    } else {
        hasBackground = false;
    }

    const ui::Geometry& geometry = GetGeometry();
    if (hasBackground) {
        if (auto painted =
                list.TryAddBrush(geometry, background.Resolve(list.Theme(), list.ColorContext()),
                                 LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    // 심각도 아이콘이다(UE SMessageLogMessageListRow — 행 왼쪽, 세로 가운데).
    const ui::StyleBrush icon = ui::StyleBrush::Svg(
        MessageSeverityIcon(severity_), ui::icons::Icon16, MessageSeveritySlot(severity_));
    const float top = (geometry.size.y - ui::icons::Icon16.y) * 0.5f;
    return list.TryAddBrush(
        geometry.MakeChild(ui::icons::Icon16, {1, 0, 0, 1, MessageRowPadding, top}, {}, {}),
        icon.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
}

ui::PointerReply MessageLogMessageRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 위치 글은 링크다: 왼쪽 누름은 행 선택 대신 원천 열기다(UE 하이퍼링크 토큰).
    if (event.button == input::MouseButton::Left && IsOverLocation(event.position)) {
        if (event.type == ui::PointerEventType::Up) {
            onOpen_.ExecuteIfBound(item_.key);
        }

        if (event.type == ui::PointerEventType::Down || event.type == ui::PointerEventType::Up) {
            return {.handled = true};
        }
    }

    return Element::OnPointerEvent(event);
}

input::MouseCursor MessageLogMessageRow::QueryMouseCursor(Vec2 position) const noexcept {
    return IsOverLocation(position) ? input::MouseCursor::Hand
                                    : Element::QueryMouseCursor(position);
}

void MessageLogMessageRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void MessageLogMessageRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

bool MessageLogMessageRow::IsOverLocation(Vec2 position) const noexcept {
    return initialized_ && hasLocation_ && location_->GetGeometry().Contains(position);
}

} // namespace rocks::editor
