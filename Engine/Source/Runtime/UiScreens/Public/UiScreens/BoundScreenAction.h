#pragma once

#include <Base/Guid.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

// 동작 표시줄에 보일 활성 화면 동작 하나다(UE GatherActiveBindings가 고른 FUIActionBindingHandle —
// Docs/Design/UiToolkit 51.7절 UG3b 4항). 게임 viewport의 PlayerScreenUi(UiWorld)가 Sync마다
// 활성 화면의 바인딩에서 모아 PlayerScreenInfo에 둔다.
//
// - domain·action: 맞춘 화면 동작 mapping이다(back이면 둘 다 비었다).
// - displayName: 바인딩 표시 값의 이름, 없으면 액션 설명이다. 뒤로 항목이면 화면의 뒤로 이름,
//   없으면 "Back"이다.
// - key: 지금 장치의 첫 key다. 면제 장치에서 key가 없으면 빈 key(InputKeyKind::None)이고 아이콘만
//   접힌다.
// - navBarPriority: 액션 metadata의 정렬 순서다(작을수록 앞).
// - back: 화면 뒤로 항목인지다(누르면 그 화면 뒤로 가기).
// - screen·screenRevision: 모을 때의 활성 화면과 그 Screen::BindingRevision이다. 단추가 클릭 때
//   화면이 아직 같은지 본다(낡은 단추는 아무것도 하지 않는다 — UG3c 2항).
//
// Text가 복사되지 않으므로 이동 전용이고 사본은 Clone이다.
struct BoundScreenAction {
    // 같은 값의 사본이다(Text는 노드를 나눠 쥔다 — 할당 실패가 없다).
    BoundScreenAction Clone() const noexcept {
        BoundScreenAction copy;
        copy.domain = domain;
        copy.action = action;
        copy.displayName = displayName.Clone();
        copy.key = key;
        copy.navBarPriority = navBarPriority;
        copy.back = back;
        copy.screen = screen;
        copy.screenRevision = screenRevision;
        return copy;
    }

    Guid domain{};
    Guid action{};
    Text displayName;
    input::InputKey key{};
    int32 navBarPriority = 0;
    bool back = false;
    ObjectHandle screen{};
    uint64 screenRevision = 0;
};

} // namespace rocks::ui
