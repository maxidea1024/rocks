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

// 글꼴 노드가 페이지 텍스처를 읽는 샘플러 종류다(UE ValidateAndGetTextureSampler). 거리장 글꼴
// 압축이면 DistanceFieldFont, 아니면 srgb에 따라 Color나 LinearColor다. 텍스처에 맞는 종류
// (MaterialTextureSamplerType)와 다르면 그 페이지는 글꼴로 읽을 수 없다.
ROCKS_MATERIALCOMPILER_API SamplerType
MaterialFontPageSamplerType(const MaterialTextureFacts& page) noexcept;

// 진단에 쓰는 샘플러 종류의 이름이다(UE EMaterialSamplerType의 표시 이름). 범위 밖이면 비었다.
ROCKS_MATERIALCOMPILER_API StringView SamplerTypeDisplayName(SamplerType type) noexcept;

} // namespace rocks::material
