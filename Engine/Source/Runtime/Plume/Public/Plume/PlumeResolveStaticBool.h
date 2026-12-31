#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeStaticBoolResolution.h>

namespace rocks {

// 렌더러 bool binding(enabledBinding 등)의 static 값을 시스템 컴파일 결과에서 푼다(Docs/Design/
// Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.3절 — UE
// UNiagaraRendererProperties::IsStaticBindingEnabled 계열). 쿠킹 처리기·편집기·에디터 실행 경로가
// 같은 함수를 쓴다.
// - 이름은 PlumeResolveBinding(binding, sourceMode, emitterName)으로 푼다. 입자로 풀리거나
//   System.·"<emitterName>." 밖 이름이면 UnsupportedNamespace다.
// - data.staticVariables(시스템 생성·갱신 기록 — 이미터 단계 쓰기는 풀린 이미터 이름으로 든다)에서
//   대소문자를 무시하고 찾는다. 없으면 NotWritten, 타입이 bool이 아니면 NotBool, 스크립트끼리
//   값이 다르면 Conflict, 아니면 Resolved(value)다.
//
// 사용 예:
//   auto resolved = PlumeResolveStaticBool(data, renderer.enabledBinding, renderer.SourceMode(),
//                                          "Fire");
//   if (resolved && resolved.Value().status == PlumeStaticBoolStatus::Resolved &&
//       !resolved.Value().value) { /* 쿠킹에서 뺀다 */ }
//
// 오류: binding.rootName이 비었으면 InvalidArgument(호출자가 먼저 거른다), OutOfMemory.
// 스레드: 읽기만 한다(data를 바꾸지 않는 동안 어느 스레드든).
ROCKS_PLUME_API Result<PlumeStaticBoolResolution>
PlumeResolveStaticBool(const PlumeCompiledSystemData& data, const PlumeAttributeBinding& binding,
                       PlumeRendererSourceMode sourceMode, StringView emitterName) noexcept;

} // namespace rocks
