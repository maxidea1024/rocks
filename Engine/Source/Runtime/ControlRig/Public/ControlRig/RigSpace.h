#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 요소의 변환을 읽고 쓰는 기준이다. 노드의 핀에 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigSpace : uint8 {
    // 부모 기준. 컨트롤은 오프셋까지 뺀 값이다.
    Local = 0,
    // rig의 원점 기준. 스켈레탈 메시에서는 컴포넌트 공간이다.
    Global = 1
};

} // namespace rocks
