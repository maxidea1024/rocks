#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Input/InputTypes.h>
#include <Localization/Text.h>

namespace rocks::ui {

// 눌린 키와 당시의 보조 키 상태를 한 값으로 전달한다. Application이 사용자별로 추적하므로
// 포커스를 받기 전부터 누르고 있던 보조 키도 미리보기 단계에서 확인할 수 있다.
struct ROCKS_UICORE_API KeyChord {
    input::Key key = input::Key::None;
    bool shift = false;
    bool control = false;
    bool alt = false;
    bool super = false;
    input::MouseButton mouse = input::MouseButton::Count;
    input::GamepadButton gamepad = input::GamepadButton::Count;

    // 장치 버튼은 한 번에 하나만 설정한다. 설정 파일에는 장치와 버튼을 구분하는 이름을 쓴다.
    bool IsValid() const noexcept;
    // 설정 파일 식별자다("S"·"MouseX1"·"GamepadSouth" — 번역하지 않는다). 화면에는
    // KeyChordText를 쓴다.
    const char* InputName() const noexcept;
    static Result<KeyChord> FromInputName(StringView name) noexcept;
    bool operator==(const KeyChord&) const noexcept = default;
};

// 단축키를 화면에 보일 Text로 만든다(UE FInputChord::GetInputText — Docs/Design/Localization 8.5절
// LZ3k3b). 수정키 글자(KeyChordModifierText)와 키 표시 이름을 Loc 패턴 "{Modifiers}{Key}"에
// 넣는다. 수정키 순서는 UE와 같은 Ctrl·Cmd(super)·Alt·Shift다. 메뉴 단축키 칸, 툴바 툴팁, 명령 표,
// 단축키 편집 상자, 키 선택기가 같이 쓰고, 묶인 레이블로 그리면 창 언어를 따른다.
//
// 사용 예:
//   auto text = KeyChordText({.key = input::Key::S, .shift = true, .control = true});
//   // 원문 문맥: "Ctrl+Shift+S", pseudo 문맥: 대괄호가 붙은 글자
//
// 빈 단축키(KeyChord{})는 빈 값 Text(IsEmpty 참)다. 오류: chord가 IsValid가 아니면
// InvalidArgument(수정키만 있고 키가 없는 단축키 포함). 문구 allocator 실패는 Fatal이다(Text).
ROCKS_UICORE_API Result<Text> KeyChordText(const KeyChord& chord) noexcept;

// 눌린 수정키 글자만이다(키는 보지 않는다 — 누르는 중인 단축키 편집 상자 "Ctrl+Shift+"). 수정키
// 이름과 구분자(Loc "+")를 UE FourModifiers 패턴에 차례로 넣는다. 눌린 수정키가 없으면 빈 값
// Text(IsEmpty 참)다. 실패하지 않는다.
//
// 사용 예:
//   Text held = KeyChordModifierText({.shift = true, .control = true}); // "Ctrl+Shift+"
ROCKS_UICORE_API Text KeyChordModifierText(const KeyChord& chord) noexcept;

// 키·마우스 버튼·패드 버튼의 표시 이름이다(UE EKeys 긴 표시 이름 — 8.5절 표). 글자·숫자·억음
// 키는 모든 언어에서 같은 값(Invariant), 그 밖은 Loc다. 계약 위반 Fatal: Key::None·Count 이상,
// MouseButton::Count 이상, GamepadButton::Count 이상.
//
// 사용 예:
//   Text name = KeyDisplayName(input::Key::PageUp); // "Page Up"
ROCKS_UICORE_API Text KeyDisplayName(input::Key key) noexcept;
ROCKS_UICORE_API Text MouseButtonDisplayName(input::MouseButton button) noexcept;
ROCKS_UICORE_API Text GamepadButtonDisplayName(input::GamepadButton button) noexcept;

} // namespace rocks::ui
