#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/TextureEnums.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

// render target에서 읽은 픽셀을 텍스처 원본과 이미지 파일로 바꾼다
// (Docs/Design/RenderTargetTexture.ko.md 8.1·8.2절). 순수 함수라 어느 스레드에서나 부른다.
namespace rocks::editor {

// 정적 텍스처의 원본 설정이다.
struct RenderTargetSourceFormat {
    TextureSourceFormat source = TextureSourceFormat::Invalid;
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    bool isSrgb = false;
};

// format의 render target을 담을 원본 설정이다. 정수 형식과 render target의 형식이 아닌 것은
// Unsupported다.
Result<RenderTargetSourceFormat> RenderTargetSourceFormatOf(graphics::PixelFormat format) noexcept;

// image의 픽셀을 RenderTargetSourceFormatOf의 원본 형식으로 바꿔 out 뒤에 잇는다. 모자란 채널은
// B 0, A 1이다. 오류: 형식은 위와 같고, 크기와 byte 수가 맞지 않으면 InvalidArgument, 할당
// 실패(out은 부르기 전 그대로다).
//
// 사용 예:
//   Array<uint8> texels(allocator);
//   for (const RenderTargetRead& image : images) {
//       if (auto added = AppendRenderTargetTexels(image, texels); !added) { return added; }
//   }
Result<void> AppendRenderTargetTexels(const RenderTargetRead& image, Array<uint8>& out) noexcept;

// format을 담는 이미지 파일의 확장자다(점 없이 "png"·"exr"). 받지 않는 형식이면 비어 있다.
StringView RenderTargetFileExtension(graphics::PixelFormat format) noexcept;

// image를 RenderTargetFileExtension의 파일 byte로 만든다(out을 바꾼다). 값을 줄이거나 감마를 바꾸지
// 않는다. 오류: 받지 않는 형식 Unsupported, 크기와 byte 수가 맞지 않음 InvalidArgument,
// 인코더의 오류, 할당 실패.
Result<void> EncodeRenderTargetFile(Allocator& allocator, const RenderTargetRead& image,
                                    Array<uint8>& out) noexcept;

} // namespace rocks::editor
