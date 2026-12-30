#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이미터 결합이 가리키는 이미터를 고르는 방식이다(UE ENiagaraDataInterfaceEmitterBindingMode —
// Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절).
ROCKS_ENUM()
enum class PlumeEmitterBindingMode : uint8 {
    // 포트를 쓰는 이미터다(입자 스크립트는 자기 이미터, 이미터 단계는 그 단계의 이미터).
    Self = 0,
    // emitterName 이미터다.
    Other = 1,
};

} // namespace rocks
