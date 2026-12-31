#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 시스템 합성 결과와 읽은 결과 형식(PlumeCompiledSystemData, PU4e3)의 즉시 상수 값
// 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/ 06.12.11-Composition.ko.md PU4e2
// liveConstants, UE RapidIterationParameters). rapidIteration이 참인 컴파일에서 모든 스크립트의
// 즉시 상수 uniform을 이름으로 하나씩 모은다(처음 나온 순서).
// - defaultValue: 처음 읽은 곳의 기본값(타입 layout 값 byte).
// - value: 요청 rapidIterationValues의 같은 이름·타입 값, 없으면 defaultValue다.
// 값 byte 길이는 둘 다 타입 값 크기다.
//
// 사용 예:
//   for (const PlumeLiveConstant& constant : compiled.liveConstants) {
//       store.Set(constant.name.View(), constant.type, constant.value.View());
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeLiveConstant {
    explicit PlumeLiveConstant(Allocator& allocator) noexcept
        : name(allocator), defaultValue(allocator), value(allocator) {
    }

    String name;
    PlumeTypeId type;
    Array<uint8> defaultValue;
    Array<uint8> value;
};

} // namespace rocks
