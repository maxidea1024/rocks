#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 컴포넌트가 저장한 자료에서 나오는 인스턴스 묶음의 정체다(Docs/Design/Ignis 14.8.11절).
// 컴포넌트와 함께 MakeLightBakeKey에 준다.
struct LightBakeInstanceGroup {
    // 묶음이 나온 에셋이다(식생 타입).
    Guid asset;
    // 에셋에 저장된 메시 조각의 번호와, 그 조각의 몇째 변환인지다.
    uint32 part = 0;
    uint32 partInstance = 0;
    // 앞의 세 값이 같은 묶음이 자료에서 앞에 몇 번 나왔는지다. 비어 있는 묶음도 센다. 보통 0이다.
    uint32 duplicate = 0;
};

} // namespace rocks
