#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Input/InputEvent.h>

// 창 IME 기록 마커(InputEventType::TextInputMethod)의 번호를 다루는 함수다(Docs/Design/UiToolkit
// 19.2절). 마커 하나를 처리하면 그 번호 이하의 기록이 모두 적용된다.
namespace rocks::input {

// 기록 번호 a가 b와 같거나 앞인지다. 번호가 한 바퀴 돌아도 맞다. 남은 기록이 2^31개보다 적을 때만
// 쓴다(창은 64개까지 둔다).
ROCKS_INPUT_API bool IsTextInputRecordAtOrBefore(uint32 a, uint32 b) noexcept;

// events의 마커 가운데 가장 나중 번호다. 마커가 없으면 비어 있다. 놓친 마커는 뒤늦게 큐에
// 들어가므로 마지막 마커의 번호가 가장 나중이라고 볼 수 없다. 배치를 버리는 쪽이 이 번호 하나로 IME
// 기록을 모두 처리한다.
//
// 사용 예:
//   if (const auto record = input::NewestTextInputRecord(events)) {
//       application.ProcessTextInput(*record);
//   }
ROCKS_INPUT_API Optional<uint32> NewestTextInputRecord(Span<const InputEvent> events) noexcept;

} // namespace rocks::input
