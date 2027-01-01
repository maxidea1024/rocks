#pragma once

#include <Base/Types.h>

namespace rocks {

// World에서 본 파라미터 컬렉션의 상태다(Docs/Design/MaterialSystem 9.8절,
// ParameterCollectionSubsystem::State).
enum class ParameterCollectionState : uint8 {
    // 이 World에서 아무도 쓰지 않았다.
    Unused,
    // 에셋을 읽는 중이다. 값을 바꾸면 적어 두었다가 읽은 뒤에 넣는다.
    Loading,
    // 값을 읽고 바꿀 수 있다.
    Ready,
    // 에셋을 읽지 못했다.
    Failed
};

} // namespace rocks
