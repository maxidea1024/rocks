#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 플레이어가 정해지지 않은 view의 번호다(장면에 싣는 선은 모든 화면에 보인다).
inline constexpr uint32 DebugViewNoPlayer = NumericLimits<uint32>::Max();

// 디버그 그리기 공급자(DebugDrawSource)와 디버그 글자 공급자(DebugTextSource)가 받는 view다.
struct DebugDrawView {
    // 카메라의 월드 위치(cm)다.
    Vec3d location;
    // 화면을 보는 로컬 플레이어의 번호다. 선을 싣는 view는 화면을 모르므로 DebugViewNoPlayer다.
    uint32 player = DebugViewNoPlayer;
};

} // namespace rocks
