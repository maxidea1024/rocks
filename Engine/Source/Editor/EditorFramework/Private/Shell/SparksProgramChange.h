#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 레벨 편집 World의 Sparks 프로그램에 일어난 일이다(ShellSparksEditScripts::SetChangeListener —
// Docs/Design/SparksLevelScriptCommands.ko.md 3.4절).
enum class SparksProgramChange : uint8 {
    // 새 프로그램을 적용했다. 새 클래스와 바뀐 필드가 보인다.
    Applied,
    // Sparks session을 새로 세웠다. 앞 session의 포인터는 끝났다.
    Rebuilt,
    // 저장한 원문의 컴파일이 실패했다. 앞 프로그램이 남아 있다. 취소한 컴파일은 알리지 않는다(변경
    // 표시가 남아 다시 컴파일한다).
    CompileFailed,
    // 컴파일한 프로그램을 적용하지 못했다. 앞 프로그램이 남아 있다.
    Refused,
    // 레벨을 다시 열거나, 옛 클래스를 쓰는 객체를 닫아야 적용된다.
    Blocked,
    // session을 새로 세우다 프로그램을 열지 못해 session이 없다. 고친 저장이 다시 세운다(그때
    // 레벨이 열려 있으면 Blocked다).
    Unavailable
};

} // namespace rocks::editor
