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
// - bindings: 첫 접촉 핀부터 핀마다 그 그래프의 변수 모드로 모은 이름들이다(바깥부터 — Binding은
//   binding 이름을 더하고 멈추고, Custom은 연결된 맵 읽기 이름을 더하고 외부 상수가 아니면 그
//   기본값 핀으로 되풀이한다 — 06.12.20절 PUD116 규칙 4). 입자 생성 커밋이 차례로 풀어 처음 풀린
//   값을 쓴다(즉시 묶음 속성의 생성 커밋 값·외부 상수 — 규칙 5).
// - defaultValue: bindings가 모두 풀리지 않을 때의 저장 기본값 byte(type layout 크기 — 안쪽 핀부터
//   핀 타입이 type과 같은 첫 저장 값)다. 비면 hasPin이 참이면 읽기 규칙 5의 기본값
//   (PlumeAttributeDefaults), 거짓이면 UE 타입 기본값이다(색 흰색·quat 항등·행렬 항등·enum 첫
//   값·그 밖 0 — 규칙 6).
// - immediate: UE 즉시 묶음이다(첫 접촉 핀이 없거나, 연결이 없고 모드가 Binding·
//   FailIfPreviouslyNotSet이 아님 — 규칙 3). 다른 미룬 속성의 binding이 이 이름을 가리킬 때 참이면
//   이 원소 값으로 풀리고, 거짓이면 다음 이름으로 간다.
// - hasPin: 첫 접촉이 맵 읽기 기본값 핀(또는 Input 노드·코드 노드 읽기의 저장 기본값)이다. binding
//   안쪽 읽기로 처음 닿으면 거짓이다(규칙 2).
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
    bool immediate = true;
    bool hasPin = false;
};

} // namespace rocks
