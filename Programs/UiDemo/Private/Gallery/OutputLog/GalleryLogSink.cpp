#include "GalleryLogSink.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

static_assert(CheckLogLayoutSyntax(GalleryLogLayout).IsEmpty(), "Invalid gallery log layout");

namespace {

LogLayout ParseGalleryLayout() noexcept {
    // 상수 패턴이라 실패하지 않는다(위 static_assert가 문법을 확인한다 — 기본 콘솔 레이아웃은 닿지
    // 않는 자리다).
    auto parsed = LogLayout::Parse(GalleryLogLayout);
    return parsed ? parsed.Value() : LogLayout::DefaultConsole();
}

} // namespace

GalleryLogSink::GalleryLogSink(SharedPtr<LogBuffer> buffer) noexcept
    : buffer_(Move(buffer)), layout_(ParseGalleryLayout()) {
}

Result<void> GalleryLogSink::Write(const LogEvent& event) noexcept {
    StringBuilder<> line(buffer_->GetAllocator());
    layout_.Render(event, {static_cast<StringBuilderBase*>(&line),
                           [](void* context, StringView text) noexcept {
                               static_cast<StringBuilderBase*>(context)->Append(text);
                           }});
    if (auto formatted = line.Status(); !formatted) {
        return formatted;
    }

    return buffer_->Append(line.View().TrimAscii());
}

} // namespace rocks::ui::gallery
