#pragma once

#include "../GalleryParts.h"

namespace rocks::ui::gallery {

// 범위 길이 표시 정밀도(길이의 비율)다.
inline constexpr double ChartsRangePrecision = 0.01;

// 차트 탭의 상태 글자다(flame chart 고름·범위 결과 — self-test가 Text를 단언한다).
class ChartsStatus {
public:
    explicit ChartsStatus(GalleryContext& context) noexcept;

    Result<void> Initialize() noexcept;
    // prefix + detail을 보인다. 실패하면 원인 경고 로그를 남긴다.
    void Report(StringView prefix, StringView detail) noexcept;
    // "Range <길이>"를 보인다.
    void ReportRange(double start, double end) noexcept;
    StringView Text() const noexcept;
    const SharedPtr<TextLabel>& Label() const noexcept;

private:
    GalleryContext& context_;
    String text_;
    SharedPtr<TextLabel> label_;
};

} // namespace rocks::ui::gallery
