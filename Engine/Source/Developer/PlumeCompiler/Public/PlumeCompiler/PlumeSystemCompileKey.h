#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 컴파일 키다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e4 —
// UE FNiagaraVMExecutableDataId와 같은 역할). 같은 키면 CompilePlumeSystem 결과(형식 byte·메시지)가
// 같으므로 캐시·쿠킹 저장소가 결과를 다시 쓴다. 키에 들어가는 것: 컴파일러·형식·VM 버전, 표지
// (optimize·rapidIteration·다듬기·압축), 엔진 상수 표, 쓰는 타입 정의(이름·layout·성분 — 타입
// 번호는 넣지 않아 등록 순서와 무관), 시스템·활성 이미터 문서 의미 해시와 출력 노드, 이미터 slot
// (id·이름·활성·표지, 다듬기를 켤 때만 보존·렌더러 목록), User 매개변수, static 값, 굽기 때 즉시
// 상수 값(uniform 때는 값이 키에 없다 — 값만 바꾸면 재컴파일하지 않는다), 모든 문서가 부르는
// 스크립트(AssetId·버전·의미 해시, static으로 고르지 않은 호출 포함). 비활성 이미터는
// id·이름·활성만 넣는다. 목록은 이름 순이라 입력 순서와 무관하다.
//
// 사용 예:
//   auto key = ComputePlumeSystemCompileKey(request);
//   if (!key) { /* 키 없이 컴파일 — 캐시를 쓰지 않음 */ }
//   if (auto found = cache.Find(key.Value()); ...) { ... }
//
// 수명: request는 CompilePlumeSystem과 같다(호출 동안 문서·해석기가 살아 있고 바뀌지 않는다).
// 오류: 문서 의미 해시 실패(그 오류 — 재경유 순환 CycleDetected 등), 요청 이름이 등록표 pool의
// 이름이 아님·모르는 타입 InvalidArgument, 할당 실패 OutOfMemory.
// 스레드: CompilePlumeSystem과 같다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<ContentHash>
ComputePlumeSystemCompileKey(const PlumeSystemCompileRequest& request) noexcept;

} // namespace rocks
