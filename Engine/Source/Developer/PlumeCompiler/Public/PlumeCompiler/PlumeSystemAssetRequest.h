#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectRegistry.h>
#include <PlumeCompiler/PlumeSystemCompileInputs.h>

// 시스템 자산에서 합성 요청을 만든다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2d — 편집 데이터).
// - 시스템 그래프(PlumeSystem.graph)의 SystemSpawn·SystemUpdate 출력 노드(꺼지지 않은 Plume.Output
//   가운데 정규 순서로 역할이 맞는 첫 노드 — 없으면 빈 id, 컴파일이 OutputNodeMissing).
// - slot마다 이미터의 버전(emitterVersion, 빈 Guid면 노출 버전) 그래프·네 출력 노드·실행 설정·
//   attributesToPreserve.
// - User 매개변수(이름·타입), 단계 스크립트(시스템 → slot 순서 → 단계 순서) liveConstants를
//   static 값(isStatic — int32)과 즉시 상수 값(position은 double → float)으로 나눈다. 같은 이름은
//   앞 것을 쓰고 Warning 로그를 남긴다.
// - 쿠킹 선택 실효 값(forCook).
// 자산의 Name과 그래프 이름은 out.registry->Names() pool의 이름이어야 한다. out은 생성자로 등록표를
// 받은 새 입력이다.
//
// 사용 예:
//   PlumeSystemCompileInputs inputs(registry);
//   if (auto built = BuildPlumeSystemCompileRequest(objects, system, true, inputs); !built) {
//       return built;
//   }
//
// 오류: 시스템이 PlumeSystem이 아님·이미터 참조가 비었거나 이미터가 아님·이미터 버전 없음·모르는
// 타입 이름 NotFound, static 값 타입이 int32 기반이 아니거나 길이가 4가 아님·position 값이 24
// byte가 아님 CorruptData(모두 Error 로그와 함께), 이름 pool 오류, 할당 실패. 실패하면 out은 쓰지
// 않는다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void>
BuildPlumeSystemCompileRequest(ObjectRegistry& objects, ObjectHandle system, bool forCook,
                               PlumeSystemCompileInputs& out) noexcept;

} // namespace rocks

#endif
