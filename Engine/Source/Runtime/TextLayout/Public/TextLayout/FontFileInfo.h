#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 글꼴 파일의 머리만 보고 종류와 하위 face 수를 안다(Docs/Design/Font 14.4절). 글꼴 라이브러리를
// 쓰지 않으므로 임포터와 쿠킹이 함께 쓴다.
//
// 사용 예:
//   auto info = text::ReadFontFileInfo(fileBytes);
//   if (!info) { … 글꼴이 아니거나 손상됐다 … }
//   for (uint32 index = 0; index < info.Value().faceCount; ++index) { … }
namespace rocks::text {

// 파일 하나에 받는 하위 face 수의 상한이다.
inline constexpr uint32 MaxFontSubFaces = 256;

// 글꼴 파일의 종류다. 이름은 윤곽의 종류를 따른다. collection은 첫 하위 face의 종류다.
enum class FontFileKind : uint8 {
    // TrueType 윤곽(ttf)이다.
    TrueType,
    // CFF 윤곽(otf)이다.
    OpenType,
    // TrueType 윤곽의 collection(ttc)이다.
    TrueTypeCollection,
    // CFF 윤곽의 collection(otc)이다.
    OpenTypeCollection,
};

constexpr bool IsFontCollection(FontFileKind kind) noexcept {
    return kind == FontFileKind::TrueTypeCollection || kind == FontFileKind::OpenTypeCollection;
}

struct FontFileInfo {
    FontFileKind kind = FontFileKind::TrueType;
    uint32 faceCount = 0;
};

// bytes(파일 전체)의 종류와 하위 face 수를 읽는다. face마다 테이블 목록이 파일 안에 있는지, 글자를
// 그리는 데 쓰는 테이블(cmap·head·hhea·maxp, 윤곽과 비트맵)이 파일 끝을 넘지 않는지도 본다. 글꼴
// 라이브러리는 파일 끝을 넘는 테이블을 조용히 버려, 잘린 파일도 빈 글자로 열기 때문이다. 필요한
// 테이블이 있는지는 보지 않는다(파일을 여는 검사 FontFileInspector가 본다).
//
// 오류: 이 형식들이 아님(WOFF·WOFF2·Type 1, 확장 목록을 쓰는 collection 1.1·2.1) Unsupported,
// 잘렸거나 모순되거나 하위 face가 0개이거나 MaxFontSubFaces를 넘음 CorruptData. 어느 스레드에서나
// 부른다.
ROCKS_TEXTLAYOUT_API Result<FontFileInfo> ReadFontFileInfo(Span<const uint8> bytes) noexcept;

} // namespace rocks::text
