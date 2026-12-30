#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <TextLayout/FontFileInfo.h>
#include <TextLayout/FontFileInspector.h>

// 글꼴 파일을 열어 보는 검사다(Docs/Design/Font 14.4절). 임포트와 임포트 창이 같은 검사를 쓴다.
namespace rocks::font_import {

// 파일 때문에 실패한 까닭이다. code가 None이면 파일과 상관없는 실패다(할당, 검사 함수 없음).
struct FontFileProblem {
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    // 열리지 않은 하위 face의 번호다.
    uint64 detail = 0;
};

// source의 하위 face를 모두 열어 정보를 faces에, 파일의 종류를 kind에 둔다. 실패하면 까닭을 로그에
// 적고 problem에 진단을 둔다. 오류: inspector가 null이거나 글꼴이 아님 Unsupported, 손상·열리지
// 않는 face CorruptData, 할당 실패.
Result<void> ReadFontFaces(const AssetImportSource& source, text::FontFileInspector inspector,
                           Array<text::FontFaceInfo>& faces, text::FontFileKind& kind,
                           FontFileProblem& problem) noexcept;

} // namespace rocks::font_import
