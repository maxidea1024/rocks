#pragma once

#include <MaterialCompiler/MaterialIrTexture.h>
#include <Object/TypeLease.h>

// 텍스처 에셋 클래스와 머티리얼 IR 텍스처 종류의 대응이다. 쿠킹 번역 입력 모으기와 조명 굽기의
// 텍스처 검사(Docs/Design/Ignis 14.9.4절)가 같은 표를 쓴다.
namespace rocks {

// type(텍스처 에셋의 타입)의 IR 종류를 out에 쓴다(UE 텍스처 클래스 — 2D 파생인 atlas도 Texture2D,
// render target은 차원이 같은 종류).
// 머티리얼 slot에 넣을 수 없는 타입이면 거짓이고 out은 그대로다.
//
// 사용 예:
//   material::IrTextureKind kind;
//   if (MaterialTextureKindOf(lease, kind) && kind == slot.kind) { ... }
ROCKS_MATERIALCOOK_API bool MaterialTextureKindOf(const TypeLease& type,
                                                  material::IrTextureKind& out) noexcept;

} // namespace rocks
