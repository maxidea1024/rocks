#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 갱신 단계만 읽는 입자 속성 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.13-BasicModules.ko.md PU4f1b — UE BuildMissingDefaults). 갱신 컴파일 결과
// attributesMissing(요청 deferMissingAttributes 참)과 입자 생성 컴파일 요청 missingDefaults가 쓴다.
// - name: 요청 등록표 NamePool의 이름("Particles.Mass" 꼴)이다.
// - type: 읽은 값 타입이다.
// - defaultValue: 읽는 핀의 저장 기본값 byte(type layout 크기)다. 비면 읽기 규칙 5의 기본값
//   (PlumeAttributeDefaults — 위치 같은 근원 값 포함, 없으면 0)이다.
//
// 사용 예:
//   for (const PlumeMissingAttribute& missing : updateCompiled.attributesMissing) {
//       // 합성이 missing.name을 속성에 더하고 원소를 입자 생성 요청 missingDefaults로 넘긴다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — byte는 만든 allocator의 배열이다).
namespace rocks {

struct PlumeMissingAttribute {
    explicit PlumeMissingAttribute(Allocator& allocator) noexcept : defaultValue(allocator) {
    }

    Name name;
    PlumeTypeId type;
    Array<uint8> defaultValue;
};

} // namespace rocks
