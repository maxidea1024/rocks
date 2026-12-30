#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeParameterBinding.h>
#include <Plume/PlumeParameterBindingWithValue.h>
#include <Plume/PlumeResolvedParameterBinding.h>

namespace rocks {

// 매개변수 binding 이름을 푼다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.4절 — UE FNiagaraParameterBinding ResolvedParameter). 빈 이름은 bound 거짓, 첫 마디
// "Emitter."(대소문자 무시)는 emitterName으로 바꾸고, 그 밖("User."·"System."·다른 이미터·static
// 변수 이름)은 그대로다.
//
// 사용 예:
//   PlumeResolvedParameterBinding resolved(allocator);
//   if (auto made = PlumeResolveParameterBinding(entry.meshParameterBinding, "Fire", resolved);
//       !made) { return made; }
//   if (resolved.bound) { Lookup(resolved.name.View()); } // "Emitter.Mesh" → "Fire.Mesh"
//
// 오류: InvalidArgument(첫 마디가 "Particles." — 입자 binding은 받지 않는다), OutOfMemory.
ROCKS_PLUME_API Result<void>
PlumeResolveParameterBinding(const PlumeParameterBinding& binding, StringView emitterName,
                             PlumeResolvedParameterBinding& out) noexcept;

// 값 binding의 기본값 byte를 그 타입으로 검사해 돌려준다(PUD218 — 인코딩은 PlumeStoredParameter와
// 같다). expectedType은 쓰는 자리가 읽을 타입 이름이다.
//
// 사용 예:
//   auto bytes = PlumeBindingValueBytes(lod, "int");
//   if (!bytes) { return bytes.Error(); }
//
// 오류: InvalidArgument(binding.type이 expectedType과 다르거나 값 byte 길이가 타입 크기와 다름),
// NotFound(타입 이름이 등록표에 없음). 돌려준 Span은 binding.value가 바뀌기 전까지만 유효하다.
ROCKS_PLUME_API Result<Span<const uint8>>
PlumeBindingValueBytes(const PlumeParameterBindingWithValue& binding,
                       StringView expectedType) noexcept;

// int 값 binding의 기본값을 읽는다(UE GetDefaultValue<int32>). 오류는 PlumeBindingValueBytes와
// 같다(타입은 "int").
ROCKS_PLUME_API Result<int32>
PlumeReadBindingInt(const PlumeParameterBindingWithValue& binding) noexcept;

// int 값 binding의 타입을 "int"로 하고 기본값을 value로 쓴다(UE SetDefaultParameter Int).
// 오류: OutOfMemory(binding은 그대로다).
ROCKS_PLUME_API Result<void> PlumeSetBindingInt(PlumeParameterBindingWithValue& binding,
                                                int32 value) noexcept;

} // namespace rocks
