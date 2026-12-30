#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompileCache.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 캐시를 거친 시스템 컴파일 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4b).
// - key: 컴파일 키(ComputePlumeSystemCompileKey). 키를 만들지 못했으면 비어 있다(캐시 없이
//   컴파일했다).
// - hit: 캐시 원소를 썼다.
// - succeeded: messages에 Error가 없다.
// - format: 결과 형식 byte(요청 즉시 상수 값을 입힌 것). 실패면 비어 있다.
// - messages: 저장한 컴파일 메시지 다음에 즉시 상수 값 메시지(ApplyPlumeLiveConstantValues)다.
//   적중과 새 컴파일이 같다.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). pin Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCachedCompile {
    PlumeCachedCompile() noexcept;
    PlumeCachedCompile(PlumeCachedCompile&& other) noexcept = default;
    PlumeCachedCompile& operator=(PlumeCachedCompile&& other) noexcept = default;
    PlumeCachedCompile(const PlumeCachedCompile&) = delete;
    PlumeCachedCompile& operator=(const PlumeCachedCompile&) = delete;

    Optional<ContentHash> key;
    bool hit = false;
    bool succeeded = false;
    Array<uint8> format;
    Array<PlumeCompileMessage> messages;
};

// 키 → cache.Find → 있으면 그 원소, 없으면 CompilePlumeSystem → 형식·메시지 쓰기 → cache.Store.
// rapidIteration이면 즉시 상수 값 없이 컴파일해 저장하고(원소가 값과 무관하다), 적중·새 컴파일
// 모두 요청 값을 ApplyPlumeLiveConstantValues로 입힌다. 값 메시지가 Error면 succeeded는 거짓이고
// format은 빈다.
//
// 사용 예:
//   PlumeMemoryCompileCache cache(EditorPlumeCacheBytes);
//   auto compiled = CompilePlumeSystemCached(inputs.Request(), cache);
//   if (compiled && compiled.Value().succeeded) { asset.compiled = compiled.Value().format; }
//
// 캐시 실패(Find·Store 오류, 손상 원소 — 메시지 byte 읽기 실패·형식이 빈 것과 Error가 어긋남·
// 형식 읽기 검사 실패·즉시 상수 구역 손상)와 키 실패(할당 실패 밖)는 Warning 로그를 남기고
// 컴파일로 이어간다(결과는 같다). 같은 키를 두 worker가 함께 놓치면 둘 다 컴파일한다(결과가 같아
// 정확성 문제는 아니다 — 진행 중 컴파일 묶기는 편집기 PU16 몫).
// 오류: 할당 실패 OutOfMemory, 새 결과 쓰기 실패(컴파일러 결함 — WritePlumeCompiledSystemData의
// InvalidArgument)는 그 오류다.
// 스레드: CompilePlumeSystem과 같다(cache는 함께 불러도 되는 구현이어야 한다).
ROCKS_PLUMECOMPILER_API Result<PlumeCachedCompile>
CompilePlumeSystemCached(const PlumeSystemCompileRequest& request,
                         PlumeCompileCache& cache) noexcept;

} // namespace rocks
