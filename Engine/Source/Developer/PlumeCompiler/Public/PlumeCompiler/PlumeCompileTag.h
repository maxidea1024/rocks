#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 단계 컴파일이 남긴 컴파일 태그 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md PUD118 — UE FNiagaraCompilerTag). Plume.OutputTag 노드의 맵
// 밖 입력마다 하나이고, 같은 이름·타입은 마지막 값이 이긴다.
// - name: 입력 핀 이름이다. 시스템·이미터 단계에서 이미터 별칭이 있으면 "<이미터>.<핀 이름>"이다.
// - type: 입력 핀 타입이다.
// - value: 값의 모든 성분이 컴파일 상수면 그 byte(type layout — bool 성분은 −1·0)다. source가
// 있으면
//   비어 있다.
// - source: 값이 uniform 하나를 그대로 읽은 것이면 그 uniform 이름(즉시 상수 이름·외부 상수
//   이름)이다. 실행 조회가 매개변수 저장소에서 그 값을 찾는다(PUO19).
//
// 사용 예:
//   for (const PlumeCompileTag& tag : compiled.compileTags) {
//       if (tag.source.IsEmpty()) { UseBytes(tag.name.View(), tag.value.View()); }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 배열은 만든 allocator의 것이다).
namespace rocks {

struct PlumeCompileTag {
    explicit PlumeCompileTag(Allocator& allocator) noexcept
        : name(allocator), value(allocator), source(allocator) {
    }

    String name;
    PlumeTypeId type;
    Array<uint8> value;
    String source;
};

} // namespace rocks
