#pragma once

#include <Localization/Text.h>

namespace rocks::ui {

// 곡선 화면이 편집 묶음의 처음과 끝을 알리는 곳이다(Docs/Design/UiToolkit 53.12.3절 — UE
// FScopedTransaction). 끌기 한 번이 여러 곡선을 바꿔도 묶음은 하나다. 에셋 편집기가 구현해 되돌리기
// 기록을 만든다. 묶음은 겹치지 않는다.
class CurveEditListener {
public:
    // 값을 처음 바꾸기 바로 앞이다. label은 되돌리기 목록에 보이는 이름이다.
    virtual void BeginEdit(const Text& label) noexcept = 0;
    // applied가 거짓이면 취소다. 화면이 이미 처음 값으로 되돌려 놓았으므로 기록만 버린다.
    virtual void EndEdit(bool applied) noexcept = 0;

protected:
    ~CurveEditListener() = default;
};

} // namespace rocks::ui
