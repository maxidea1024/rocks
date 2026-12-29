#pragma once

#include <Core/Text/StringView.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>

// 키의 표시 이름이다(Docs/Design/InputActions 9.5절). 키보드 키와 버튼은 UiCore의 이름(단축키
// 표시와 같다)이고, 축·터치·제스처는 이 모듈이 가진다.
namespace rocks::editor {

// key의 표시 이름이다("Space Bar", "Gamepad Left Thumbstick X-Axis"). 잘못된 키는 "None"이다.
//
// 사용 예:
//   const Text name = InputKeyDisplayName(input::InputKey::FromKey(input::Key::Space));
Text InputKeyDisplayName(input::InputKey key) noexcept;

// 바인딩에 적힌 키 이름의 표시 이름이다. 빈 이름은 "None", 엔진이 모르는 이름은 적힌 글자
// 그대로다.
Text StoredInputKeyDisplayName(StringView storedName) noexcept;

// 적힌 이름을 엔진이 모르는지다(그 매핑은 평가기가 건너뛴다 — 4.2절). 빈 이름은 모르는 이름이
// 아니다. "None"이라는 글자는 평가기도 모르는 이름이다.
bool IsUnknownInputKeyName(StringView storedName) noexcept;

} // namespace rocks::editor
