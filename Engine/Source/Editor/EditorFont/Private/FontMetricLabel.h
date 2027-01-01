#pragma once

#include "FontMetricShape.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// 글자 위에 글꼴 metric을 겹쳐 그리는 레이블이다(Docs/Design/Font 17.8절 — UE 글꼴 편집기의 Draw
// Font Metrics). 자리는 이 레이블이 그리는 글리프에서 읽으므로 표시와 글자가 어긋나지 않는다.
//
// 사용 예:
//   auto label = SharedPtr<FontMetricLabel>::TryMake(allocator, allocator);
//   (void)label.Value()->BindText(text, shaper, {.size = 24, .font = key});
//   label.Value()->SetDrawsMetrics(true);
//
// UI 스레드 전용이다.
class FontMetricLabel final : public ui::TextLabel {
    ROCKS_UI_ELEMENT(FontMetricLabel, ui::TextLabel)

public:
    explicit FontMetricLabel(Allocator& allocator) noexcept;

    void SetDrawsMetrics(bool draws) noexcept;

    bool DrawsMetrics() const noexcept {
        return draws_;
    }

    // 지금 글자의 metric을 out에 채운다(앞 내용은 지운다). 차례는 그리는 차례다: 글리프, 글자 묶음,
    // 기준선, 줄. 그릴 것이 없는 글리프(빈칸)는 빠진다. 오류: 할당 실패.
    Result<void> CollectMetrics(Array<FontMetricShape>& out) const noexcept;

    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Allocator& allocator_;
    bool draws_ = false;
};

} // namespace rocks::editor
