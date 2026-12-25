#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 텍스처 에셋 객체 texture의 번역 사실을 out에 읽는다(Docs/Design/MaterialSystem 12.8절). 쿠킹 입력
// 모으기와 편집기의 샘플러 종류 맞추기(Docs/Design/MaterialEditor 9.2절 MEN7)가 함께 쓴다. 머티리얼
// slot에 넣을 수 없는 타입이면 거짓이고 out은 그대로다. 오류: 타입 얻기, 객체 빌리기.
//
// 사용 예:
//   material::MaterialTextureFacts facts;
//   auto read = ReadMaterialTextureFacts(registry, access, asset, texture, facts);
//   if (read && read.Value()) { ... }
ROCKS_MATERIALCOOK_API Result<bool>
ReadMaterialTextureFacts(ObjectRegistry& registry, const ObjectAccessContext& access, Guid asset,
                         ObjectHandle texture, material::MaterialTextureFacts& out) noexcept;

} // namespace rocks
