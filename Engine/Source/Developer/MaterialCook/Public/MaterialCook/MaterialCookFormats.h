#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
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

struct TargetProfile;

// <엔진 폴더>/Config/ShaderFormats/<id>.json5 전부를 id 순으로 읽어 형식 사실을 out에 쓴다(out을
// 비우고 채운다). compilable을 주면 이 컴퓨터에서 컴파일할 수 있는 형식의 id도 같은 차례로 쓴다
// (자리만 둔 형식과 다른 호스트의 형식은 빠진다. 도구를 설치했는지는 보지 않는다 — 비우고 채운다).
// 오류: 엔진 폴더·형식 폴더를 찾지 못함 NotFound, 정의를 읽지 못함 InvalidArgument
// (영어 Log에 파일·이유), 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
LoadMaterialCookFormats(Allocator& allocator, Array<shader::ShaderFormatFacts>& out,
                        Array<String>* compilable = nullptr) noexcept;

// formats에서 id인 형식의 사실이다(없으면 null). formats보다 오래 쓰지 않는다.
ROCKS_MATERIALCOOK_API const shader::ShaderFormatFacts*
FindMaterialCookFormat(Span<const shader::ShaderFormatFacts> formats, StringView id) noexcept;

// 에디터가 머티리얼을 번역할 때 쓰는 형식이다: 호스트 프로필(ReadHostTargetProfile)의 첫 backend의
// 첫 형식이다. 프로필에 형식이 없거나 formats에 없으면 null이다. formats보다 오래 쓰지 않는다.
ROCKS_MATERIALCOOK_API const shader::ShaderFormatFacts*
FindHostMaterialFormat(const TargetProfile& profile,
                       Span<const shader::ShaderFormatFacts> formats) noexcept;

} // namespace rocks
