#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <TextureTools/TextureSourceConvert.h>

// 텍스처 선형 풀기다(Docs/Design/AssetSystem 12.17.7절 "선형 풀기" — Ignis 14.8.4절 IG3d3 요청):
// 에디터 도구가 텍스처 값을 CPU에서 읽을 때 원본 mip 0 또는 쿠킹 mip 하나를 RGBA32F 선형
// (LinearColor)으로 푼다. 굽기 추출(하늘 cube·IES)과 굽기 머티리얼 평가가 쓴다.
//
// 사용 예:
//   Array<LinearColor> texels(allocator);
//   if (texture.source.format != TextureSourceFormat::Invalid) {
//       auto bulk = package.BulkBytes(texture.source.bulk);
//       (void)DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
//                                       bulk.Value(), texels);
//   } else {
//       (void)DecodeTexturePlatformMip(allocator, texture.platformData, 0, mipBytes, texels);
//   }
namespace rocks {

class Texture;
struct TexturePlatformData;
struct TextureSource;

// 원본 색 채널의 감마다(UE UTexture::GetGammaSpace(0) — Texture.cpp 3189–3213): 8비트 정수 원본(G8·
// GA8·RGBA8)에 sRGB가 켜져 있으면 sRGB, useLegacyGamma면 Pow22, 그 밖은 선형이다.
ROCKS_TEXTURETOOLS_API TextureSourceGamma TextureSourceGammaOf(const Texture& texture) noexcept;

// 원본 source의 mip 0(모든 slice)을 RGBA32F 선형으로 out에 쓴다(앞 내용은 지운다). texel 순서는
// slice 순, slice 안 행 우선이고 수는 sizeX × sizeY × numSlices다. bulk는 원본 bulk byte 전체(mip
// 사슬 — 앞의 mip 0만 읽는다)다. gamma는 원본 채널의 감마(TextureSourceGammaOf)다. Texture 객체를
// 받지 않으므로 값 사본으로 다른 스레드에서 부를 수 있다.
//
// 오류: 원본 형식 Invalid·크기 0·slice 0 InvalidArgument, bulk가 mip 0보다 짧음 CorruptData,
// ConvertTextureSource의 오류(작업 메모리 상한 CapacityExceeded 등), 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> DecodeTextureSourceLinear(Allocator& allocator,
                                                              const TextureSource& source,
                                                              TextureSourceGamma gamma,
                                                              Span<const uint8> bulk,
                                                              Array<LinearColor>& out) noexcept;

// 원본 source의 mip 0(모든 slice)에서 첫 채널(G나 R)만 out에 쓴다(앞 내용은 지운다). 정수 형식은
// 0–1로 나누고 감마는 풀지 않는다. 높이나 마스크처럼 값 하나만 읽을 때 쓴다: 네 채널을 float로 푸는
// DecodeTextureSourceLinear보다 메모리를 훨씬 덜 쓴다. texel 순서와 bulk는 그 함수와 같다.
//
// 오류: 원본 형식 Invalid·크기 0·slice 0 InvalidArgument, bulk가 mip 0보다 짧음 CorruptData, 할당
// 실패.
ROCKS_TEXTURETOOLS_API Result<void> DecodeTextureSourceChannel(const TextureSource& source,
                                                               Span<const uint8> bulk,
                                                               Array<float>& out) noexcept;

// 쿠킹 데이터 data의 mip 하나를 RGBA32F 선형으로 out에 쓴다(앞 내용은 지운다). bytes는 그 mip의
// 모든 slice byte(TextureMipData::byteSize — 스트리밍 mip은 mip bulk, 상주 꼬리는 tailBulk의
// tailOffset부터)다. texel 순서·수는 DecodeTextureSourceLinear와 같다(크기는 data.mips[mip],
// slice는 data.numSlices — Volume은 sizeZ).
//
// 형식: R8·R16·BGRA8·RGBA8(sRGB 짝)·R16F·RGBA16F·R32F·RGBA32F는 texel 식, BC1·BC3·BC4·BC5·BC6H·
// BC7(sRGB 짝)·EAC R11은 Texture 블록 디코더, ASTC 다섯(sRGB 짝)은 DecodeAstcBlocks다. 단일 채널
// 형식은 (R, 0, 0, 1)이고 그다음 data의 스위즐을 적용한다. sRGB 형식이거나 data.srgb면 RGB를
// 선형으로 바꾼다(알파는 그대로).
//
// 오류: mip 범위 밖·크기 0·slice 0 InvalidArgument, 위 밖의 형식 Unsupported, bytes 길이가 형식의
// mip 크기와 다름 CorruptData, DecodeAstcBlocks의 오류, 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> DecodeTexturePlatformMip(Allocator& allocator,
                                                             const TexturePlatformData& data,
                                                             uint32 mip, Span<const uint8> bytes,
                                                             Array<LinearColor>& out) noexcept;

} // namespace rocks
