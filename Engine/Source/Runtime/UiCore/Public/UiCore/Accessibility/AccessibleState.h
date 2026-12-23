#pragma once

#include <Core/Optional.h>
#include <UiCore/Accessibility/AccessibleCheck.h>

namespace rocks::ui {

// 역할 밖의 접근성 상태다(Docs/Design/UiToolkit 53.14.3절). 비어 있으면 그 상태가 없는 요소다.
struct AccessibleState {
    // 펼침이다(콤보·트리 항목·펼침 영역·하위 메뉴).
    Optional<bool> expanded{};
    Optional<AccessibleCheck> checked{};
    // 고를 수 있는 항목이면 골랐는지다(목록 행·탭·라디오).
    Optional<bool> selected{};
    // 항목을 고르는 묶음이면 여럿을 고를 수 있는지다(목록·탭 묶음·라디오 묶음).
    Optional<bool> multiSelect{};
    // 그 묶음의 선택이 바뀔 때마다 다른 값이다. 보이는 항목만 요소를 만드는 묶음(ListView)이 쓴다.
    // 새로 나타난 항목이 방금 골라진 것인지, 고른 채 화면 밖에 있던 것인지를 이 값으로 가른다.
    uint32 selectionVersion = 0;
    // 트리 항목의 깊이와, 형제 중 순서·개수다. 1부터 세고 0은 모름이다. 화면 밖 행은 요소가 없어도
    // 판독기가 "12개 중 3번째"를 읽게 한다.
    uint32 level = 0;
    uint32 position = 0;
    uint32 setSize = 0;
};

} // namespace rocks::ui
