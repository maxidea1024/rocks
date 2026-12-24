#pragma once

// 요소 바뀜 통지가 어디서 왔는지다(Docs/Design/Navigation 5.5절 NV5d, 8.7.1절). 통지를 받은 때
// 정해 값으로 나른다. 다음 Tick에 처리하는 경로에서는 편입 창이 이미 닫혀 있다.
#include <Object/ObjectHandle.h>

namespace rocks::navigation {

struct NavNoticeOrigin {
    // 편입 창 안에서 온 통지면 그 레벨이다. 아니면 null이다.
    ObjectHandle adoptedLevel;
    // 저장 셀이 오르내려 생긴 통지다(저장한 navmesh가 이미 담고 있는 요소).
    bool streaming = false;

    bool IsRuntimeChange() const noexcept {
        return adoptedLevel.IsNull() && !streaming;
    }
};

// 같은 대상에 모인 두 통지를 합친다. 하나라도 실행 중 바뀜이면 실행 중 바뀜이다.
inline NavNoticeOrigin MergeNoticeOrigins(const NavNoticeOrigin& first,
                                          const NavNoticeOrigin& second) noexcept {
    return first.IsRuntimeChange() ? first : second;
}

} // namespace rocks::navigation
