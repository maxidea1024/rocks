#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 셰이더 숫자·글자 찍기용 mini font다(Docs/Design/Renderer 51.4.5절 PP1e1 — UE MiniFontCommon.ush·
// GetMiniFontTexture). UE와 같은 배치(ASCII 32–127, 글자마다 8 × 8, 가로 96칸 — 768 × 8, r 채널)의
// 텍스처를 UE 콘텐츠 대신 코드 표로 만든다. 셰이더 쪽은
// Engine/Shaders/Private/Common/MiniFont.rsh다.
//
// 사용 예:
//   uint8 texels[render::MiniFontTextureWidth * render::MiniFontCharacterSize];
//   render::BuildMiniFontTexels(Span<uint8>(texels, sizeof(texels)));   // R8Unorm 768 × 8
//   const bool on = render::MiniFontTexel('E', 1, 0);
namespace rocks::render {

// 글자 한 변(픽셀 — UE NATIVE_CHARACTER_RES), 첫 글자 code, 글자 수, 텍스처 폭이다.
inline constexpr int32 MiniFontCharacterSize = 8;
inline constexpr int32 MiniFontFirstCode = 32;
inline constexpr int32 MiniFontLastCode = 127;
inline constexpr int32 MiniFontGlyphCount = MiniFontLastCode - MiniFontFirstCode + 1;
inline constexpr int32 MiniFontTextureWidth = MiniFontGlyphCount * MiniFontCharacterSize;
// 텍스처 값(켬 255 — R8Unorm 1.0, 끔 0)이다.
inline constexpr uint8 MiniFontTexelOn = 255;

// 글자 code(32–127 밖은 UE처럼 자른다)의 (x, y) 칸이 켜져 있는가다. x·y가 [0, 8) 밖이면 거짓이다
// (UE D3D 범위 밖 Load = 0).
ROCKS_RENDERER_API bool MiniFontTexel(int32 code, int32 x, int32 y) noexcept;

// R8Unorm 768 × 8 텍스처 값(행 우선, 첫 행이 위)을 채운다. out이 768 × 8보다 작으면 거짓이다.
ROCKS_RENDERER_API bool BuildMiniFontTexels(Span<uint8> out) noexcept;

} // namespace rocks::render
