#include "MessageLogMessageRow.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 아이콘 둘레 여백과 글 위아래 여백이다(UE SMessageLogMessageListRow.cpp 102–137행).
constexpr float MessageRowIconPadding = 2.0f;
constexpr float MessageRowTextTop = 4.0f;
// 글이 시작하는 자리다: 아이콘 칸과 글 조각의 왼쪽 여백 2.
constexpr float MessageRowTextLeft = 2 * MessageRowIconPadding + ui::icons::Icon16.x + 2.0f;
// 코드, 메시지, 위치 링크 사이 간격이다(Mono 한 글자쯤 — UE의 글 조각은 앞뒤에 빈칸이 있다).
constexpr float MessageRowCellGap = 8.0f;
constexpr ui::FontStyle MessageRowFont{.typeface = ui::Typeface::Mono, .size = 9.0f};
// 위치 링크 폭의 상한(행 폭에 대한 몫)이다 — 긴 경로가 메시지를 밀어내지 않는다.
constexpr float MessageRowLocationShare = 0.4f;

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

Result<void> PlaceMessageCell(ui::Element& cell, const ui::Geometry& row, float x,
                              float width) noexcept {
    return cell.ArrangeIfNeeded(row.MakeChild({width > 0 ? width : 0.0f, cell.GetDesiredSize().y},
                                              {1, 0, 0, 1, x, MessageRowTextTop}, {}, {}));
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

    SharedPtr<ui::TextLabel>* labels[] = {&code_, &text_};
    for (SharedPtr<ui::TextLabel>* slot : labels) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 메시지는 툴팁(잘린 글 전체)을 받는다.
        if (slot == &code_) {
            label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        }

        if (slot == &text_) {
            if (auto cut = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, MessageRowFont);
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
        bound = code_->BindText(Text::FromValue(message.code), shaper_, MessageRowFont);
    }

    if (bound) {
        bound = text_->BindText(Text::FromValue(message.text), shaper_, MessageRowFont);
    }

    if (bound && hasLocation_) {
        bound = BindLocation(location.View(), message.location);
    }

    // 잘못 묶은 행이 앞 메시지의 링크를 보이지 않게 한다.
    hasLocation_ = hasLocation_ && bound;
    if (location_) {
        location_->SetVisibility(hasLocation_ ? ui::Visibility::Visible
                                              : ui::Visibility::Collapsed);
    }

    if (!bound) {
        Log::Warning(LogEditorFramework, "Message Log row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

Result<void> MessageLogMessageRow::BindLocation(StringView text,
                                                const MessageLogLocation& location) noexcept {
    if (location_) {
        if (auto bound = location_->SetText(Text::FromValue(text)); !bound) {
            return bound;
        }
    } else {
        auto link = SharedPtr<ui::Hyperlink>::TryMake(allocator_, allocator_, shaper_);
        if (!link) {
            return Result<void>::Failure(link.Error());
        }

        MessageLogMessageRow* self = this;
        auto built = link.Value()->Initialize(
            {.text = Text::FromValue(text),
             .font = MessageRowFont,
             .onNavigate = Delegate<void()>::CreateLambda(
                 [self]() noexcept { self->onOpen_.ExecuteIfBound(self->item_.key); })});
        if (built) {
            built = TryAddChild(link.Value());
        }

        if (!built) {
            return built;
        }

        location_ = link.Value();
        location_->SetClipToBounds(true);
    }

    return ui::SetTextToolTip(*location_, allocator_, shaper_,
                              Text::FromValue(location.HasPath() ? location.path : location.name));
}

Vec2 MessageLogMessageRow::ComputeDesiredSize(float) const noexcept {
    return {0, MessageLogMessageRowHeight};
}

Result<void> MessageLogMessageRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 아이콘, 코드, 메시지, 위치 링크를 이어 놓는다. 모자라면 메시지가 줄어든다.
    const float codeWidth = code_->GetDesiredSize().x;
    const float textX =
        codeWidth > 0 ? MessageRowTextLeft + codeWidth + MessageRowCellGap : MessageRowTextLeft;
    const float linkWidth = hasLocation_ ? math::Min(location_->GetDesiredSize().x,
                                                     geometry.size.x * MessageRowLocationShare)
                                         : 0.0f;
    const float textRoom =
        geometry.size.x - textX - (hasLocation_ ? linkWidth + MessageRowCellGap : 0.0f);
    const float textWidth = math::Max(math::Min(text_->GetDesiredSize().x, textRoom), 0.0f);
    auto arranged = PlaceMessageCell(*code_, geometry, MessageRowTextLeft, codeWidth);
    if (arranged) {
        arranged = PlaceMessageCell(*text_, geometry, textX, textWidth);
    }

    if (arranged && hasLocation_) {
        arranged = PlaceMessageCell(*location_, geometry, textX + textWidth + MessageRowCellGap,
                                    linkWidth);
    }

    return arranged;
}

Result<void> MessageLogMessageRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    // 심각도 아이콘이다(UE SMessageLogMessageListRow — 행 왼쪽 위).
    const ui::StyleBrush icon = ui::StyleBrush::Svg(
        MessageSeverityIcon(severity_), ui::icons::Icon16, MessageSeveritySlot(severity_));
    return list.TryAddBrush(
        geometry.MakeChild(ui::icons::Icon16,
                           {1, 0, 0, 1, MessageRowIconPadding, MessageRowIconPadding}, {}, {}),
        icon.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
