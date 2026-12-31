#pragma once

#include "EditedFontFile.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditedFontFiles;

// 열린 FontFace 객체 face의 글꼴 파일이다. face는 다른 패키지에 있어도 된다. 오류: 읽지 못하는
// 객체, 열린 패키지가 아님 NotFound, 글꼴 파일이 없음 NotFound, EditedFontFiles::Open의 오류.
//
// 사용 예:
//   auto file = OpenFontFaceFile(packages, files, entry.face);
//   if (file) { ShowFontFaceNames(*combo, *file.Value(), entry.subFaceIndex); }
Result<SharedPtr<const EditedFontFile>>
OpenFontFaceFile(EditorPackageSet& packages, EditedFontFiles& files, ObjectHandle face) noexcept;

} // namespace rocks::editor
