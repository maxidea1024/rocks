#include "ChartsStatus.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Charts/ChartTicks.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogChartsSample{"UiDemo.Charts"};
constexpr StringView InitialStatus = "Click a flame event or drag on its ruler";

} // namespace

ChartsStatus::ChartsStatus(GalleryContext& context) noexcept
    : context_(context), text_(context.allocator) {
}

Result<void> ChartsStatus::Initialize() noexcept {
    auto label = MakeText(context_, InitialStatus);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label_ = label.Value();
    return text_.TryAssign(InitialStatus);
}

void ChartsStatus::Report(StringView prefix, StringView detail) noexcept {
    if (!label_) {
        return;
    }

    text_.Clear();
    auto shaped = text_.TryAppend(prefix);
    if (shaped) {
        shaped = text_.TryAppend(detail);
    }

    if (shaped) {
        shaped = context_.text.SetText(*label_, text_.View(), NormalFont);
    }

    if (!shaped) {
        Log::Warning(LogChartsSample, "The charts status could not be shown: {Error}",
                     ErrorCodeName(shaped.Error()));
    }
}

void ChartsStatus::ReportRange(double start, double end) noexcept {
    String duration(context_.allocator);
    const double length = end - start;
    auto formatted = FormatChartTime(length, length * ChartsRangePrecision, duration);
    if (!formatted) {
        Log::Warning(LogChartsSample, "The selected range could not be formatted: {Error}",
                     ErrorCodeName(formatted.Error()));
        return;
    }

    Report("Range ", duration.View());
}

StringView ChartsStatus::Text() const noexcept {
    return text_.View();
}

const SharedPtr<TextLabel>& ChartsStatus::Label() const noexcept {
    return label_;
}

} // namespace rocks::ui::gallery
