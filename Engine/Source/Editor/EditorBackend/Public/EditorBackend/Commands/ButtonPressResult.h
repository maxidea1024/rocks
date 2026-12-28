#pragma once

#include <EditorBackend/Commands/CommandTypes.h>

namespace rocks::editor {

// 누르기가 실패한 단계다. 같은 오류 코드라도 단계마다 뜻이 다르므로(함수가 돌려준 Busy와 닫지 않은
// 편집의 Busy), 사용자에게 원인을 보이는 쪽은 이것으로 가른다.
enum class ButtonPressFailure : uint8 {
    // 실패하지 않았다.
    None,
    // 부르기 전에 거부했다. 까닭은 command.issue이고, 문서 revision이 어긋났으면 status가
    // Conflict다.
    Rejected,
    // 부르지 못했거나 함수가 도중에 멈췄다(fault, 막힌 변경).
    Stopped,
    // 함수가 끝까지 돌고 스스로 실패를 돌려줬다. command.error는 함수의 오류다.
    Returned,
    // 함수가 편집을 열어 둔 채 끝났거나 누르기의 Transaction을 닫으려 했다.
    OpenEdit,
    // 함수는 끝났지만 달라진 값을 기록하지 못했다(저장할 수 없는 패키지, 통째로 뜰 수 없는 객체).
    Record,
};

// EditCommands::PressButton의 결과다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 b2b-D7).
struct ButtonPressResult {
    // 상태와 오류다. 함수가 실패했거나 변경을 기록하지 못했으면 Failed이고, 어느 객체에서
    // 멈췄는지는 targetIndex다(특정 객체의 실패가 아니면 NoTargetIndex).
    CommandResult command{};
    // 실패한 단계다(성공이면 None).
    ButtonPressFailure failure = ButtonPressFailure::None;
    // 모든 객체의 함수가 끝까지 돌았는지다. 거짓이면 fault나 막힌 변경으로 도중에 멈췄다. 함수가
    // 끝까지 돈 뒤 스스로 실패를 돌려준 것은 참이다.
    bool finished = false;
    // 실패한 누르기가 바꾼 값을 모두 되돌렸는지다. 성공이나 거부면 참이다(되돌릴 것이 없다).
    // 거짓이면 Error 로그가 남았고 일부 값이 바뀐 채다.
    bool reverted = true;
    // 저장되는 값이 달라진 객체 수다(실패하면 되돌리기 전에 센 수).
    uint32 changedObjects = 0;
};

} // namespace rocks::editor
