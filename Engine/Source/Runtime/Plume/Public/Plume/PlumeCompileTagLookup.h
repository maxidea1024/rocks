#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class PlumeParameterStore;

// 태그 생성 포트 함수의 외부 함수 선언에 번역기가 더하는 specifier key다(값은 태그 이름 접두 —
// 9.19.3절, UE NDIDebugDrawLocal::CompilerTagKey). 포트 결합(Bind)이 이 값으로 태그를 찾는다.
inline constexpr StringView PlumeCompilerTagKeySpecifier = "CompilerTagKey";

// 스크립트의 컴파일 태그 값을 찾는다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.4절 — UE UNiagaraScript::GetCompilerTag). 이름(byte 그대로)·타입이 같은 태그가 있으면
// out에 값을 쓰고 참이다. 값 차례:
// 1. 태그의 값 byte.
// 2. 근원이 data.liveConstants의 같은 이름·타입이면 그 value(즉시 상수 — UE 스크립트 즉시 상수
//    저장소).
// 3. 근원이 users의 같은 이름·타입 값이면 그 값(UE override 저장소 — users가 null이면 건너뜀).
// 셋 다 없으면 거짓이다(out은 그대로). 엔진 값·인스턴스 속성 근원은 찾지 못한다(UE도 같다).
//
// 사용 예:
//   float radius = 10.0f;
//   auto found = PlumeFindCompileTag(data, data.systemUpdate, "Module.Draw.Radius",
//                                    PlumeTypes::Float, &instance.Users(),
//                                    Span<uint8>(reinterpret_cast<uint8*>(&radius),
//                                    sizeof(radius)));
//
// 인자: script는 data 안의 스크립트다. 오류: out 크기가 타입 값 크기와 다르면(등록되지 않은
// 타입 포함) InvalidArgument이고 out은 그대로다. 스레드: data·users를 쓰는 스레드.
ROCKS_PLUME_API Result<bool> PlumeFindCompileTag(const PlumeCompiledSystemData& data,
                                                 const PlumeCompiledScriptData& script,
                                                 StringView name, PlumeTypeId type,
                                                 const PlumeParameterStore* users,
                                                 Span<uint8> out) noexcept;

} // namespace rocks
