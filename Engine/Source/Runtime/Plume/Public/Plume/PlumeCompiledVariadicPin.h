#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 외부 함수 선언의 가변 핀 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절, UE FNiagaraVariableBase — VariadicInputs·Outputs).
// - name: 노드 핀 이름이다(출력이 입력 핀과 이름이 같아도 "#Out" 없는 이름). 채널 포트는 채널 변수
//   이름으로 읽는다.
// - type: 등록 타입 이름이다(PlumeTypeRegistry::Name).
//
// 사용 예(Bind 안):
//   for (const PlumeCompiledVariadicPin& pin : info.variadicInputs) {
//       // pin.name으로 채널 변수를 찾고 pin.type과 변수 타입을 맞춰 본다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
struct PlumeCompiledVariadicPin {
    explicit PlumeCompiledVariadicPin(Allocator& allocator) noexcept
        : name(allocator), type(allocator) {
    }

    String name;
    String type;
};

} // namespace rocks
