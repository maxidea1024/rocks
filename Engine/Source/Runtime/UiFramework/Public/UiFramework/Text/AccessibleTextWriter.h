#pragma once

#include <Core/Math/Interval.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/Accessibility/AccessibleTextContent.h>
#include <UiCore/Geometry.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 편집 부품이 판독기에 줄 글을 만드는 도구다(Docs/Design/UiToolkit 53.14.6절). 화면 줄과 그 안의
// 글자를 글의 차례대로 넣고 Finish로 끝낸다. UTF-16 위치와 단어 경계는 여기서 계산한다. 어느
// 함수든 실패하면 content를 버린다.
//
// 사용 예:
//   Result<bool> Memo::GetAccessibleTextContent(AccessibleTextContent& content) const noexcept {
//       AccessibleTextWriter writer(allocator_, label_->GetGeometry().render, content);
//       auto done = writer.AddLabel(*label_);
//       done = done ? writer.Finish(*shaper_, anchor_, caret_) : Move(done);
//       return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
//   }
class ROCKS_UIFRAMEWORK_API AccessibleTextWriter {
public:
    // render는 넣을 좌표를 창 좌표로 바꾸는 변환이다. content는 비어 있어야 하고 이 객체보다 오래
    // 살아야 한다.
    AccessibleTextWriter(Allocator& allocator, const AffineTransform2D& render,
                         AccessibleTextContent& content) noexcept;

    // 화면 줄을 시작한다. vertical은 줄의 세로 구간이다.
    Result<void> BeginLine(Interval<float> vertical) noexcept;
    // 지금 줄에 글자(caret이 서는 묶음) 하나를 더한다. text는 비어 있지 않은 올바른 UTF-8이고,
    // horizontal은 가로 구간이다. 줄바꿈도 글자 하나("\n")다.
    Result<void> AddCharacter(StringView text, Interval<float> horizontal) noexcept;
    // 배치한 레이블의 줄과 글자를 모두 더한다. 좌표는 레이블의 로컬이다. 글꼴을 기다리는 레이블은
    // 원문을 줄바꿈으로만 나누고 자리는 모두 0이다.
    Result<void> AddLabel(const TextLabel& label) noexcept;
    // 배치한 레이블의 묶음마다 가로 구간을 spans에 쓴다(번째는 글의 차례). 그려지지 않는 줄바꿈은
    // 비어 있다. 글자를 AddCharacter로 직접 넣는 부품이 쓴다.
    static Result<void> MeasureCharacters(const TextLabel& label,
                                          Array<Interval<float>>& spans) noexcept;
    // 단어 경계와 선택을 채운다. anchor와 caret은 지금까지 넣은 글의 byte 위치다. 줄을 하나도 넣지
    // 않았으면 InvalidArgument다.
    Result<void> Finish(TextShaper& shaper, usize anchor, usize caret) noexcept;

    // 지금까지 넣은 글의 byte 수다.
    usize ByteCount() const noexcept;

private:
    // 자리를 모르는 글을 더한다(글자는 code point 하나씩이다).
    Result<void> AddPendingText(StringView text) noexcept;
    Result<void> WriteWords(TextShaper& shaper) noexcept;

    Allocator& allocator_;
    AffineTransform2D render_;
    AccessibleTextContent& content_;
    // 넣은 글(UTF-8)과 그 UTF-16 길이다.
    String source_;
    uint32 length_ = 0;
};

} // namespace rocks::ui
