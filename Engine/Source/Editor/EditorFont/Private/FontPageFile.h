#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Texture/TextureEnums.h>

namespace rocks::editor {

// 페이지 하나의 원본 화소 모양이다(TextureSource의 한 장짜리 원본).
struct FontPageShape {
    TextureSourceFormat format = TextureSourceFormat::Invalid;
    uint32 width = 0;
    uint32 height = 0;

    friend constexpr bool operator==(const FontPageShape&, const FontPageShape&) noexcept = default;
};

// 고른 그림을 페이지에 넣지 못한 까닭이다.
enum class FontPageFileProblem : uint8 {
    None,
    // 그림 파일이 아니거나 손상됐거나, 받지 않는 형식이다.
    Unreadable,
    // 크기가 페이지와 다르다.
    WrongSize,
    // 알파가 없거나 모두 불투명하다. 페이지의 글자는 알파에만 있으므로 넣으면 글자마다 네모가 된다.
    NoAlpha,
};

// 읽은 결과다. width·height는 파일의 크기다(Unreadable이면 0).
struct FontPageFileCheck {
    FontPageFileProblem problem = FontPageFileProblem::None;
    uint32 width = 0;
    uint32 height = 0;
};

// 미리 구운 글꼴의 페이지를 그림 파일로 내보내고 읽는다(Docs/Design/Font 17.7절 — UE
// FFontEditor::ExportPage·ImportPage). 내보낸 파일을 그대로 읽으면 화소가 byte까지 같다. 알파가
// 0인 화소의 색도 남는다. 스레드를 가리지 않는다.
//
// 사용 예(손질해서 되돌리기):
//   Array<uint8> png(allocator);
//   if (auto done = EncodeFontPage(allocator, shape, pixels, png); !done) { return done; }
//   ... 그림 편집기에서 고친다 ...
//   Array<uint8> edited(allocator);
//   auto check = DecodeFontPage(allocator, file, "Title_Page_0.png", shape, edited);
//   if (check && check.Value().problem == FontPageFileProblem::None) { /* edited를 넣는다 */ }

// 정수 형식(G8·GA8·RGBA8과 16비트)의 페이지를 PNG로 out에 쓴다. 오류: 화소의 수가 모양과 다름
// InvalidArgument, 실수 형식 Unsupported, 압축과 할당의 오류.
Result<void> EncodeFontPage(Allocator& allocator, const FontPageShape& shape,
                            Span<const uint8> pixels, Array<uint8>& out) noexcept;

// PNG나 TGA 파일 file을 shape의 형식으로 pixels에 읽는다. 넣을 수 없는 그림이면 성공이고 까닭이
// problem에 있으며 pixels는 비어 있다. path는 서명이 없는 TGA를 알아보는 데 쓴다. 오류: 알파가
// 없거나 실수인 shape Unsupported, 할당 실패.
Result<FontPageFileCheck> DecodeFontPage(Allocator& allocator, Span<const uint8> file,
                                         StringView path, const FontPageShape& shape,
                                         Array<uint8>& pixels) noexcept;

// 정수 형식의 페이지를 화면에 그릴 RGBA8로 out에 바꾼다. 알파가 없는 형식은 불투명하다. 오류:
// 화소의 수가 모양과 다름 InvalidArgument, 실수 형식 Unsupported, 할당 실패.
Result<void> ConvertFontPageToRgba8(const FontPageShape& shape, Span<const uint8> pixels,
                                    Array<uint8>& out) noexcept;

} // namespace rocks::editor
