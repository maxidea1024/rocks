#pragma once

namespace rocks::ui {

// 글꼴 에셋의 사용권이다(Docs/Design/UiToolkit 53.21.5절 15항). 레이블이 SharedPtr로 쥐고 글꼴을
// 만든 쪽이 WeakPtr로 본다. 쥔 레이블이 하나도 없는 글꼴은 놓을 수 있다. 숨기거나 배치하지 않은
// 글자도 사용권을 쥐므로 글꼴이 놓이지 않는다. 내용은 없다.
struct FontUse {};

} // namespace rocks::ui
