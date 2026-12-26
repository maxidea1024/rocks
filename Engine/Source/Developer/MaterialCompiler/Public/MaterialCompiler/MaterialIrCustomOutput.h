#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialCustomOutputFrequency.h>

namespace rocks::material {

// 모듈에 결과가 있는 사용자 출력 하나다(Docs/Design/Terrain 14.6.1절). 번호 k의 결과 slot은
// "<name><k>"이고, 연결이 없어 만들지 않은 번호는 결과가 없다. 뜻은 MaterialCustomOutputKind와
// 같다.
struct IrCustomOutput {
    StringView name;
    StringView defineName;
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel;
    // 출력 수다(결과가 없는 번호도 센다).
    uint32 count = 0;
    // 모듈이 등록한 노드의 출력인가다. 엔진 노드의 출력은 정의가 고정이라 IR hash에 쓰지 않는다.
    bool registered = false;
};

} // namespace rocks::material
