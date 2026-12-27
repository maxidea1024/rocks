#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 새 프로젝트를 만들지 못했을 때의 "Create Project" 창이다(Docs/Design/RocksStrata 43.4.3절 6 — UE
// SOutputLogDialog). 까닭과 도구 출력을 보인다. 출력은 고르고 복사할 수 있는 읽기 전용 칸이고(비면
// 없다), 왼쪽 아래 단추는 까닭과 출력을 모두 복사한다.
//
// from이 붙은 창 위에 모달로 열고 연 대화상자를 돌려준다(self-test가 닫는다 — 창이 스스로 쥐므로
// 놓아도 된다). 글은 부르는 동안만 빌린다. 오류: 할당·셰이핑 오류, 창을 열지 못함.
//
// 사용 예:
//   auto shown = OpenNewProjectFailure(allocator, shaper, *view, job.FailureText(), job.Output());
Result<SharedPtr<ui::CustomDialog>>
OpenNewProjectFailure(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                      const ui::Element& from, StringView reason, StringView output) noexcept;

} // namespace rocks::editor
