#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCompiler/PlumeMissingBinding.h>

// 갱신 단계가 쓰기보다 먼저 읽는 입자 속성 하나의 생성 기본값이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1b — UE BuildMissingDefaults·
// HandleReadUnknownMissingDefault). 갱신 컴파일 결과 attributesMissing(요청
// deferMissingAttributes 참)과 입자 생성 컴파일 요청 missingDefaults가 쓴다.
// - name: 요청 등록표 NamePool의 이름("Particles.Mass" 꼴)이다.
// - type: 읽은 값 타입이다.
// - bindings: 읽는 핀의 기본값 핀에 연결된 맵 읽기 이름들이다(바깥부터 — 외부 상수 이름에서
//   멈춘다). 입자 생성 커밋이 차례로 풀어 처음 풀린 값을 쓴다.
// - defaultValue: bindings가 모두 풀리지 않을 때의 저장 기본값 byte(type layout 크기 — 안쪽 핀부터
//   핀 타입이 type과 같은 첫 저장 값)다. 비면 읽기 규칙 5의 기본값(PlumeAttributeDefaults — 위치
//   같은 근원 값 포함, 없으면 0)이다.
//
// 사용 예:
//   for (const PlumeMissingAttribute& missing : updateCompiled.attributesMissing) {
//       // 합성이 모르는 missing.name을 속성에 더하고 원소를 입자 생성 요청 missingDefaults로
//       // 넘긴다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 배열은 만든 allocator의 것이다).
namespace rocks {

struct PlumeMissingAttribute {
    explicit PlumeMissingAttribute(Allocator& allocator) noexcept
        : bindings(allocator), defaultValue(allocator) {
    }

    Name name;
    PlumeTypeId type;
    Array<PlumeMissingBinding> bindings;
    Array<uint8> defaultValue;
};

} // namespace rocks
