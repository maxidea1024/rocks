#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <TextLayout/TextBackend.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditedFontFiles;
struct EditedFontFile;

// 미리보기가 그릴 face다.
struct PreviewFace {
    // 글꼴 파일이다. 미리보기가 쥐고 있으면 갱신마다 다시 읽지 않는다.
    SharedPtr<const EditedFontFile> file{};
    // 하위 face 번호는 0이다. 부르는 쪽이 file의 faces를 보고 정한다.
    text::FontFaceDesc desc{};
};

// 열려 있는 FontFace 객체를 저장하지 않은 편집까지 읽는다(Docs/Design/Font 17.8·17.9절). 그릴 수
// 없으면 거짓이고 problem에 까닭의 화면 문구를 둔다. useLineOverrides는 MakeFontFaceDesc와 같다.
//
// 사용 예:
//   PreviewFace face;
//   Text problem;
//   if (!ReadPreviewFace(allocator, packages, files, handle, true, face, problem)) {
//       ShowProblem(Move(problem));
//   }
bool ReadPreviewFace(Allocator& allocator, EditorPackageSet& packages, EditedFontFiles& files,
                     ObjectHandle face, bool useLineOverrides, PreviewFace& out,
                     Text& problem) noexcept;

} // namespace rocks::editor
