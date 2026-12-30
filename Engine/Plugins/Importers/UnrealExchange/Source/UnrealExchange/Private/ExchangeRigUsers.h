#pragma once

#include <AssetDatabase/AssetService.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UnrealExchange/ExchangeBundle.h>
#include <UnrealExchange/ExchangeDiagnostic.h>
#include <UnrealExchange/ExchangeImportRun.h>

namespace rocks::exchange_detail {

// 이번 실행이 다시 임포트한 rig를 쓰는 rig를 컴파일해 보고, 컴파일되지 않는 것을 RigUserBroken으로
// 알린다(Docs/Design/UnrealExchange 28.5절). 함수를 부르는 rig와 모듈로 끼운 rig, 그리고 그것들을
// 쓰는 rig를 끝까지 본다. 이번 실행에서 함께 임포트한 rig는 보지 않는다. 에셋은 바꾸지 않고, 이
// 함수가 연 패키지는 모두 닫는다.
//
// 진단은 다시 임포트한 에셋의 것이고 글은 깨진 rig의 논리 경로다. 까닭은 로그에 남는다.
//
// 오류: 색인, 이름, 할당의 오류와 패키지를 닫지 못한 오류. 열 수 없는 rig는 오류가 아니라 깨진
// rig다.
Result<void> CheckRigUsers(const ExchangeBundle& bundle, const ExchangeImportResult& result,
                           AssetService& service, Allocator& allocator,
                           ExchangeDiagnostics& diagnostics) noexcept;

} // namespace rocks::exchange_detail
