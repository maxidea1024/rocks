#pragma once

#include "BakeTexture.h"
#include "BakeTextureInput.h"
#include "BakeTextureOptions.h"
#include "BakeTextureSource.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 굽기 텍스처 빌드다(Docs/Design/Ignis 14.9.4절): 쿠킹과 같은 빌드에서 LOD 편향과 손실 부호화를 뺀
// 값(BuildTextureLinear)을, 원본이 없으면 쿠킹 mip을 푼 값을 표본용 자료로 만든다.
//
// 사용 예(하늘 — 첫 mip만):
//   BakeTextureOptions options;
//   options.channels = TextureLinearChannels::Swizzled;
//   options.firstMipOnly = true;
//   // 게임 스레드
//   ReadBakeTextureInput(reader, source, options, bulks, input, failure);
//   // 작업 스레드
//   BuildBakeTexture(allocator, source, input, options, texture, failure);
namespace rocks::bake_texture {

// source와 input(같은 options로 읽은 것)으로 out을 만든다(앞 값은 지운다). 빌드할 수 없으면
// failure에 남기고 성공을 돌려준다(out은 쓰지 않는다). Stored 채널에서 ASTC 노멀 배치(X = R, Y =
// A)만 Y를 G로 옮긴다. 오류: 할당 실패. 스레드: 아무 스레드(source를 읽기만 한다).
ROCKS_IGNIS_API Result<void> BuildBakeTexture(Allocator& allocator, const BakeTextureSource& source,
                                              const BakeTextureInput& input,
                                              const BakeTextureOptions& options, BakeTexture& out,
                                              BakeTextureFailure& failure) noexcept;

} // namespace rocks::bake_texture
