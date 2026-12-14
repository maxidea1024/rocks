#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트 그래프 입력 핀 값(GraphNode.inputDefaults의 Record)이다(PUD54 — Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.4절). value는 매개변수 저장소 값 형식(핀 타입 layout의 값
// byte — 5.8.1절, Plume.Input defaultValue와 같다)이다. 크기가 핀 타입 valueBytes와 다르면
// 컴파일러가 InvalidPinValue 오류로 거부한다. 값이 없는 핀의 기본값은 컴파일러 규칙이다(연산 핀은
// ParsePlumeOpDefault, 그 밖은 0).
//
// 사용 예(float 핀 1.5):
//   PlumePinValue pin(allocator);
//   const float value = 1.5f;
//   pin.value.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
ROCKS_STRUCT()
struct PlumePinValue {
    ROCKS_GENERATED_BODY()

    explicit PlumePinValue(Allocator& allocator) noexcept : value(allocator) {
    }

    ROCKS_PROPERTY() Array<uint8> value;
};

} // namespace rocks
