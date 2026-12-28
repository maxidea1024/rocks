#pragma once

#include <Base/Types.h>

namespace rocks {

// 요소의 변환을 읽고 쓰는 기준이다.
enum class RigSpace : uint8 {
    // 부모 기준. 컨트롤은 오프셋까지 뺀 값이다.
    Local,
    // rig의 원점 기준. 스켈레탈 메시에서는 컴포넌트 공간이다.
    Global
};

} // namespace rocks
