#pragma once

#include <Base/Types.h>

namespace rocks {

// UE rig의 노드를 옮기지 못한 까닭이다(Docs/Design/UnrealExchange 27.9절). 경고
// AssetDiagnosticCode::UntranslatedRigNode의 detail이다. 번호는 바꾸지 않고 끝에만 더한다.
enum class ExchangeRigNodeProblem : uint32 {
    // Rocks에 같은 일을 하는 노드가 없다.
    NoMatch = 0,
    // Rocks rig에 없는 타입의 값을 쓴다.
    Type = 1,
    // 상수여야 하는 설정에 연결이 있다.
    LinkedSetting = 2,
    // UE의 낡은 노드이고 올리는 길이 없다.
    Deprecated = 3,
    // 부르는 함수나 이벤트가 없다.
    MissingFunction = 4,
    // 만든 노드를 Rocks의 컴파일러가 거절했다. 이 임포터의 결함이다.
    CompileError = 5
};

} // namespace rocks
