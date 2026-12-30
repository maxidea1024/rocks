#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeEmitterBindingMode.h>

namespace rocks {

// 포트가 읽고 쓰는 이미터 하나를 가리킨다(UE FNiagaraDataInterfaceEmitterBinding —
// Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절). EmitterPropertiesPort와
// ParticleReadPort(PU8f5)가 쓴다. 실행 때 PlumeResolveEmitterBinding이 이미터 slot으로 푼다.
// - mode: Self(포트를 쓰는 이미터) 또는 Other(기본 — emitterName 이미터).
// - emitterName: Other일 때 이미터 이름(ASCII 대소문자 무시 비교 — UE FName). Self에서는 쓰지
//   않는다.
//
// 사용 예:
//   binding.mode = PlumeEmitterBindingMode::Other;
//   (void)binding.emitterName.TryAssign("Sparks");
//
// 수명: 문자열은 allocator에서 빌린다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeEmitterBinding {
    ROCKS_GENERATED_BODY()

    explicit PlumeEmitterBinding(Allocator& allocator) noexcept : emitterName(allocator) {
    }

    ROCKS_PROPERTY() PlumeEmitterBindingMode mode = PlumeEmitterBindingMode::Other;
    ROCKS_PROPERTY() String emitterName;
};

} // namespace rocks
