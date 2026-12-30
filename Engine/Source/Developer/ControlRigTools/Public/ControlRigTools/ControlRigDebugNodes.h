#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일러가 디버그 노드(RigNodeType::isDebug)를 어떻게 하는지다(Docs/Design/ControlRig 9.11절).
//
// Remove는 배포용 쿠킹이 쓴다. 디버그 노드와 그 노드만 읽던 값 노드가 프로그램에 없다. 나머지의
// 결과는 Keep과 같다.
enum class ControlRigDebugNodes : uint8 {
    Keep,
    Remove
};

} // namespace rocks
