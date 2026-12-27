#pragma once

#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

namespace rocks::material {

// 텍스처에 맞는 샘플러 종류다(UE GetSamplerTypeForTexture — MaterialExpressionUtils.cpp). 번역의
// 샘플 종류 검사(Docs/Design/MaterialSystem 6.10절 V10)와 편집기의 저절로
// 맞추기(Docs/Design/MaterialEditor 9.2절 MEN7)가 같은 값을 쓴다. forceNoVirtual이면 가상
// 텍스처여도 비가상 종류다.
//
// 사용 예:
//   MaterialTextureFacts facts;
//   if (auto read = ReadMaterialTextureFacts(registry, access, asset, texture, facts);
//       read && read.Value()) {
//       writer.WriteEnum("samplerType", MaterialTextureSamplerType(facts));
//   }
ROCKS_MATERIALCOMPILER_API SamplerType
MaterialTextureSamplerType(const MaterialTextureFacts& facts, bool forceNoVirtual = false) noexcept;

// 진단에 쓰는 샘플러 종류의 이름이다(UE EMaterialSamplerType의 표시 이름). 범위 밖이면 비었다.
ROCKS_MATERIALCOMPILER_API StringView SamplerTypeDisplayName(SamplerType type) noexcept;

} // namespace rocks::material
