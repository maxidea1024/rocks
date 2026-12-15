#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 매개변수 설정 노드(Plume.Assignment) 대상 하나의 기본값이다(6.12.7절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, PUD64). 대상에 연결·override·즉시 상수가
// 없을 때 쓴다. 둘 중 하나만 둔다:
// - value: 대상 타입의 layout 값 byte(5.8절). 비면 타입 0이다.
// - binding: 엔진 상수 이름(예: "Engine.DeltaTime" — PlumeEngineConstants에 대상과 같은 타입으로
//   있어야 한다). 들어온 맵에서 그 이름을 읽는다(UE 기본값 글이 엔진 상수 이름인 경우).
//   static 대상에는 둘 수 없다(엔진 상수는 실행 값이다).
// 둘 다 두거나 binding이 표에 없거나 타입이 다르거나 static 대상이면 컴파일러가
// InvalidNodeProperties를 낸다.
//
// 사용 예:
//   PlumeAssignmentDefault fallback(allocator);
//   fallback.binding = names.Intern("Engine.DeltaTime");
ROCKS_STRUCT()
struct PlumeAssignmentDefault {
    ROCKS_GENERATED_BODY()

    explicit PlumeAssignmentDefault(Allocator& allocator) noexcept : value(allocator) {
    }

    ROCKS_PROPERTY() Array<uint8> value;
    ROCKS_PROPERTY() Name binding;
};

} // namespace rocks
