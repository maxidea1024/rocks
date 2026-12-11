#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 보고 하나가 적어 두는 실패 칸 수다. 넘친 실패는 수만 센다.
inline constexpr usize MaxApplyReportEntries = 8;

// Widget::ApplyProperties가 Element에 값을 넣다가 거부되거나 규칙대로 다르게 읽은 필드를 모은다
// (Docs/Design/UiToolkit 46.7절). Widget이 적용을 마치면 실패가 있을 때 위젯마다 Warning 한 번을
// 남긴다 — setter를 거치지 않은 값(Details 직접 편집, 손으로 고친 애셋)이 조용히 무시되지 않게.
//
// 사용 예:
//   void SizeBoxWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
//       auto& native = StaticElementCast<SizeBox>(element);
//       report.Check("minimumSize", native.SetSizeRange(minimumSize_, maximumSize_));
//   }
//
// field는 문자열 리터럴이다 — 보고는 가리키기만 한다. 값을 만든 필드의 도구 이름(ROCKS_PROPERTY
// Name)을 쓰고, 여러 필드로 만든 값은 "pieceSize/pieceTint"처럼 /로 잇는다. 도구 필드가 없는
// 값(ROCKS_NATIVE)은 `_` 없는 멤버 이름을 쓴다(예: "style").
class PropertyApplyReport {
public:
    struct Entry {
        StringView field;
        ErrorCode error = ErrorCode::None;
        // 거부가 아니라 규칙대로 바꿔 읽었다(Corrected).
        bool corrected = false;
    };

    // result가 실패면 field와 오류를 적는다.
    void Check(StringView field, const Result<void>& result) noexcept {
        if (!result) {
            Add(field, result.Error(), false);
        }
    }

    // 값을 규칙대로 다르게 읽었다(예: Content 모양의 spread를 0으로). 오류는 InvalidArgument다.
    void Corrected(StringView field) noexcept {
        Add(field, ErrorCode::InvalidArgument, true);
    }

    bool IsClean() const noexcept {
        return count_ == 0 && overflow_ == 0;
    }

    Span<const Entry> Entries() const noexcept {
        return Span<const Entry>(entries_, count_);
    }

    // 칸이 모자라 적지 못한 실패 수다.
    usize OverflowCount() const noexcept {
        return overflow_;
    }

private:
    void Add(StringView field, ErrorCode error, bool corrected) noexcept {
        if (count_ == MaxApplyReportEntries) {
            ++overflow_;
            return;
        }

        entries_[count_++] = Entry{field, error, corrected};
    }

    Entry entries_[MaxApplyReportEntries]{};
    usize count_ = 0;
    usize overflow_ = 0;
};

} // namespace rocks::ui
