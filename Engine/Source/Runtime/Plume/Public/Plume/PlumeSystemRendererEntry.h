#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 시스템 패키지 안 slot 이미터 사본의 고른 판에 있는 렌더러 하나다(CollectPlumeSystemRenderers —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3·10.19.4절).
// - slot: 시스템 emitters 번호다.
// - renderer: 고른 판 renderers 번호다(건너뛴 빈 칸도 번호를 센다).
// - handle: 렌더러 객체다(null이 아니다).
struct PlumeSystemRendererEntry {
    uint32 slot = 0;
    uint32 renderer = 0;
    ObjectHandle handle{};
};

} // namespace rocks
