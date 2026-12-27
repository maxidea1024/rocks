#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeEmitterBindingMode.h>

namespace rocks {

struct PlumeCompiledSystemData;
struct PlumeEmitterBinding;

// 이미터 결합을 이미터 slot으로 푼다(UE FNiagaraDataInterfaceEmitterBinding::Resolve —
// Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절). 실행 객체 초기화와 편집기
// 문제 모으기(PU8h)가 같은 함수를 쓴다.
// - Other: emitterName이 비면 −1, 아니면 compiled.emitters[i].name이 같은(ASCII 대소문자 무시) 첫
//   slot이다.
// - Self: 근원 source의 origin 원소 sourceEmitter 이름의 slot이다. User 근원·sourceEmitter가 빈
//   원소는 −1이다(User 매개변수는 Self가 될 수 없다).
// 꺼진 이미터 slot도 푼다. 못 풀면 −1이다(부르는 쪽이 알린다 — 조용한 기본값 금지).
//
// 사용 예:
//   const int32 slot = PlumeResolveEmitterBinding(mode, name, *context.compiled, context.source);
//   if (slot < 0) { Log::Warning(...); }
//
// 전제: source < compiled.portSources.Size().
ROCKS_PLUME_API int32 PlumeResolveEmitterBinding(PlumeEmitterBindingMode mode,
                                                 StringView emitterName,
                                                 const PlumeCompiledSystemData& compiled,
                                                 uint32 source) noexcept;

// 두 결합이 같은가(UE operator== — mode가 같고 이름이 ASCII 대소문자 무시로 같음).
ROCKS_PLUME_API bool PlumeSameEmitterBinding(const PlumeEmitterBinding& left,
                                             const PlumeEmitterBinding& right) noexcept;

} // namespace rocks
