#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Code/CodeToken.h>

namespace rocks::ui {

// 언어의 구문을 줄 단위로 나눈다(Docs/Design/UiToolkit 53.13.3절 — UE ISyntaxTokenizer). 언어를
// 맡은 쪽이 구현한다. C 계열 문법이면 CFamilyTokenizer에 키워드만 넘겨도 된다.
//
// 여러 줄에 걸친 것(블록 주석 등)은 state로 잇는다. state는 토큰기가 뜻을 정하는 수이고 문서
// 처음은 0이다. 같은 줄과 같은 state에는 늘 같은 답을 해야 한다 — 편집기는 끝 state가 전과 같으면
// 그 아래 줄을 다시 나누지 않는다.
//
// 사용 예(#으로 시작하는 줄만 주석인 언어):
//   class NoteTokenizer final : public CodeTokenizer {
//       Result<uint32> TokenizeLine(StringView line, uint32, Array<CodeToken>& out)
//           const noexcept override {
//           const bool note = line.StartsWith("#");
//           auto added = out.TryPushBack(
//               {line.ByteCount(), note ? CodeTokenKind::Comment : CodeTokenKind::Text});
//           return added ? Result<uint32>::Success(0) : Result<uint32>::Failure(added.Error());
//       }
//       StringView LineComment() const noexcept override { return "#"; }
//   };
class ROCKS_TOOLELEMENTS_API CodeTokenizer {
public:
    virtual ~CodeTokenizer() noexcept;

    // line(줄 끝 없음)을 앞에서부터 빈틈없이 나눠 out에 더하고 다음 줄의 시작 state를 돌려준다. 빈
    // 줄은 더할 것이 없다. 오류는 할당 실패뿐이다(문법에 맞지 않는 글은 Error 조각으로 둔다).
    virtual Result<uint32> TokenizeLine(StringView line, uint32 state,
                                        Array<CodeToken>& out) const noexcept = 0;
    // 한 줄 주석을 여는 글자다. 비면 주석 켜고 끄기(Ctrl+/)를 쓰지 못한다(기본).
    virtual StringView LineComment() const noexcept;
};

} // namespace rocks::ui
