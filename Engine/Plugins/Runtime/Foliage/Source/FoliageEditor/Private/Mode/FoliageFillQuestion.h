#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

namespace ui {

class Element;
class TextShaper;

} // namespace ui

// count그루를 채울지 묻는 창을 from 위에 띄운다. 그러겠다고 답하면 accept를 부른다. 창이 닫히기
// 전에 돌아온다. 창을 열지 못하면 Warning을 남기고 채우지 않는다. UI 스레드 전용이다.
void AskFoliageFill(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper, uint64 count,
                    Delegate<void()>&& accept) noexcept;

// 모드가 물을 때 부르는 함수다. 편집기는 AskFoliageFill을 준다.
using FoliageFillAsk = Delegate<void(const ui::Element&, const SharedPtr<ui::TextShaper>&, uint64,
                                     Delegate<void()>&&)>;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
