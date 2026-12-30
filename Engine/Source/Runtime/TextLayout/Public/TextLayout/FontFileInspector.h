#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <TextLayout/FontTypes.h>

namespace rocks::text {

// 글꼴 파일의 하위 face를 실행과 같은 라이브러리로 모두 열어 보는 함수다(Docs/Design/Font 14.4절).
// 구현은 TextLayoutBackend의 InspectFontFile이고, 라이브러리에 의존할 수 없는 도구
// 모듈(FontTools)에 호스트가 넘긴다.
//
// bytes는 파일 전체다. 성공하면 out은 하위 face마다 하나다. 열지 못하거나 유니코드 문자 맵이 없는
// face가 있으면 CorruptData이고, out에는 그 앞의 face까지 있으므로 out.Size()가 그 번호다. 그 밖의
// 오류: 할당 실패. 상태가 없어 어느 스레드에서나 부른다.
//
// 사용 예:
//   Array<text::FontFaceInfo> faces(allocator);
//   if (auto inspected = inspector(allocator, bytes, faces); !inspected) {
//       return context.Fail(AssetDiagnosticCode::InvalidSource, inspected.Error(), faces.Size());
//   }
using FontFileInspector = Result<void> (*)(Allocator& allocator, Span<const uint8> bytes,
                                           Array<FontFaceInfo>& out) noexcept;

} // namespace rocks::text
