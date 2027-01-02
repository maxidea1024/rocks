#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Texture/TextureEnums.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 출력 그림을 텍스처 원본으로 바꾼다(Docs/Design/TextureGraph.ko.md 6.2절).
//
// 사용 예:
//   const TextureOutputFormat format = TextureOutputFormatOf(output.kind);
//   Array<uint8> bytes(allocator);
//   (void)EncodeTextureOutput(image, output.width, output.height, format, bytes);
//   texture.source.format = format.source;
//   texture.compressionSettings = format.compression;
//   texture.srgb = format.srgb ? 1 : 0;
namespace rocks::texturegraph {

// 쓰임이 정하는 원본 형식과 텍스처 설정이다.
struct TextureOutputFormat {
    TextureSourceFormat source = TextureSourceFormat::RGBA8;
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    bool srgb = true;
};

// 모르는 kind는 Color다.
ROCKS_TEXTUREGRAPHTOOLS_API TextureOutputFormat
TextureOutputFormatOf(TextureOutputKind kind) noexcept;

// image의 width x height 화소를 format의 원본 byte(mip 0 하나)로 out에 쓴다(앞 내용은 지운다). 1x1
// 그림이면 그 색으로 채운다. 정수 형식은 [0, 1]로 자르고, 실수 형식은 형식의 최댓값으로 자른다.
// NaN은 0이다. 오류: 그림 크기가 다르거나 지원하지 않는 원본 형식이면 InvalidArgument, 할당 실패.
ROCKS_TEXTUREGRAPHTOOLS_API Result<void> EncodeTextureOutput(const TextureImage& image,
                                                             uint32 width, uint32 height,
                                                             const TextureOutputFormat& format,
                                                             Array<uint8>& out) noexcept;

} // namespace rocks::texturegraph
