#pragma once

#include <TextLayout/FontFileInspector.h>

namespace rocks::text {

// 글꼴 파일의 하위 face를 모두 열어 정보를 out에 둔다(Docs/Design/Font 14.4절). 글꼴 임포터에
// 넘기는 검사 함수다(FontFileInspector). InitializeTextLibraries를 부르지 않아도 된다. 부를 때마다
// 라이브러리를 만들고 부수므로 상태가 없고 어느 스레드에서나 부른다. bytes는 부르는 동안만 읽고,
// allocator는 FreeType의 할당에도 쓴다.
//
// 오류: 열지 못하는 face나 유니코드 문자 맵, 글리프, 필수 테이블(head·hhea·maxp)이 없는 face가 있음
// CorruptData(이유는 로그, out은 그 앞까지), 2GiB를 넘음 CapacityExceeded, OutOfMemory.
//
// 사용 예:
//   importers.font.SetInspector(&text::InspectFontFile);
ROCKS_TEXTLAYOUTBACKEND_API Result<void>
InspectFontFile(Allocator& allocator, Span<const uint8> bytes, Array<FontFaceInfo>& out) noexcept;

} // namespace rocks::text
