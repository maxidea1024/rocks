#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::ui {

class TextShaper;
class UserWidget;

// widget의 트리에 셰이퍼가 없으면 shaper를 준다(Docs/Design/AudioSystem 3.59.4절). 트리는 초기화할
// 때 생기므로 먼저 초기화한다. shaper가 null이면 무동작이다. 오류: 초기화와 트리 Resolve의 오류.
//
// 사용 예(화면을 만들어 붙이는 쪽 — Element를 만들기 전):
//   (void)ProvideTextShaper(objects, widget, viewports->TextShaper());
Result<void> ProvideTextShaper(ObjectRegistry& objects, UserWidget& widget,
                               const SharedPtr<TextShaper>& shaper) noexcept;

} // namespace rocks::ui
