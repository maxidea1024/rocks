#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 읽은 컴파일 결과의 컴파일 태그 하나다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.4절 — 형식 구역 CompileTags, UE FNiagaraCompilerTag).
// - name: 태그 이름(지속 디버그 도형이면 <CompilerTagKey>.<서명 입력 이름>)이다.
// - type: 값 타입이다.
// - source가 비면 value가 값 byte(타입 layout, valueBytes)이고, 아니면 value가 비고 source가
//   uniform 이름(즉시 상수 Constants.…·User 매개변수 User.… 등)이다.
//
// 사용 예:
//   for (const PlumeCompiledTagData& tag : data.systemUpdate.compileTags) {
//       if (tag.source.IsEmpty()) { /* tag.value가 값 */ }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledTagData {
    explicit PlumeCompiledTagData(Allocator& allocator) noexcept
        : name(allocator), value(allocator), source(allocator) {
    }

    String name;
    PlumeTypeId type;
    Array<uint8> value;
    String source;
};

} // namespace rocks
