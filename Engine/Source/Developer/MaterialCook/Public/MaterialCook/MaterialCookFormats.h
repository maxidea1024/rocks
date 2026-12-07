#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 머티리얼 쿠킹 처리기의 형식 사실 읽기다(Docs/Design/MaterialSystem 12.8절 MS3d3·MS3d4 — 처리기는
// 등록 때 프로필을 모르므로 알려진 형식 정의 전부의 사실을 받는다).
//
// 사용 예(호스트):
//   Array<shader::ShaderFormatFacts> formats(allocator);
//   if (auto loaded = LoadMaterialCookFormats(allocator, formats); loaded) {
//       material.SetFormats(formats.View());
//   }
namespace rocks {

// <엔진 폴더>/Config/ShaderFormats/<id>.json5 전부를 id 순으로 읽어 형식 사실을 out에 쓴다(out을
// 비우고 채운다). 오류: 엔진 폴더·형식 폴더를 찾지 못함 NotFound, 정의를 읽지 못함 InvalidArgument
// (영어 Log에 파일·이유), 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
LoadMaterialCookFormats(Allocator& allocator, Array<shader::ShaderFormatFacts>& out) noexcept;

} // namespace rocks
