#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeResolvedBinding.h>
#include <Plume/PlumeRendererSourceMode.h>

// 렌더러 binding 이름 규칙이다(UE FNiagaraVariableAttributeBinding::SetValue·CacheValues·
// SetAsPreviousValue — Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.3절).
// 이름공간 판정과 이미터 이름 비교는 ASCII 대소문자를 구분하지 않는다.
namespace rocks {

// 쓰는 사람이 고른 완전한 이름(name)으로 binding의 rootName·source를 정한다(UE SetValue 갈래 순서).
// 첫 마디가 Particles·StackContext·Emitter·<emitterName>·System·User인지와 소스 모드로 정하고, 그
// 밖의 이름(이름공간 없음 포함)은 그대로 두고 source를 바꾸지 않는다. type은 바꾸지 않는다.
//
// 사용 예:
//   PlumeSetBindingName(binding, "Particles.Color", PlumeRendererSourceMode::Particles, "Fire");
//
// 오류: OutOfMemory(binding은 앞 상태 그대로).
ROCKS_PLUME_API Result<void> PlumeSetBindingName(PlumeAttributeBinding& binding, StringView name,
                                                 PlumeRendererSourceMode sourceMode,
                                                 StringView emitterName) noexcept;

// binding을 푼다(UE CacheValues). 이름이 실제로 있는지는 쓰는 쪽(컴파일러 다듬기·런타임 layout)이
// 본다. rootName이 "<emitterName>."로 시작하면(옛 이름) 그 마디를 떼고 푼다.
//
// 오류: OutOfMemory(out.parameterName은 앞 상태 그대로).
ROCKS_PLUME_API Result<void> PlumeResolveBinding(const PlumeAttributeBinding& binding,
                                                 PlumeRendererSourceMode sourceMode,
                                                 StringView emitterName,
                                                 PlumeResolvedBinding& out) noexcept;

// 이전 프레임 값 binding을 만든다(UE SetAsPreviousValue). out은 source ImplicitFromSource·원
// type에서 시작하고, 완전한 이전 이름을 PlumeSetBindingName으로 정한다. 원 binding이 입자·이미터로
// 풀리면 그 이름공간(Particles·Emitter)을 붙인 뒤 첫 마디 뒤에 Previous를 넣는다(결과 rootName은
// "Previous.X", Explicit 소스는 그대로 — PUD203). System·User 이름은 마디가 둘 이상이면 첫 마디
// 뒤·하나면 맨 앞에 넣는다. 이미 Previous 마디가 있으면 넣지 않는다. 원 binding이 묶이지 않았으면
// out도 묶이지 않는다.
//
// 오류: OutOfMemory(out은 정해지지 않은 상태 — 다시 쓰기 전에 쓰지 않는다).
ROCKS_PLUME_API Result<void> PlumeMakePreviousBinding(const PlumeAttributeBinding& source,
                                                      PlumeRendererSourceMode sourceMode,
                                                      StringView emitterName,
                                                      PlumeAttributeBinding& out) noexcept;

// 완전한 이름 name의 "Emitter." 별칭을 이미터 고유 이름으로 풀어 out에 쓴다(첫 마디 비교는 대소문자
// 무시 — UE IsInNameSpace). 별칭이 아니면 name 그대로다. 머티리얼 attribute binding(10.12.4절)과
// PlumeParameterBinding(10.14.4절 PUD217)이 저장한 화면 이름을 쓸 때 푼다.
//
// 사용 예:
//   PlumeResolveEmitterAlias("Emitter.Heat", "Fire", out); // out == "Fire.Heat"
//
// 오류: OutOfMemory(out은 정해지지 않은 상태).
ROCKS_PLUME_API Result<void> PlumeResolveEmitterAlias(StringView name, StringView emitterName,
                                                      String& out) noexcept;

} // namespace rocks
