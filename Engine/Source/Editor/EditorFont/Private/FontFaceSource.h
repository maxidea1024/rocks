#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditDocument;

// 문서에 든 FontFace의 글꼴 파일이 있는 자리다. 글꼴 파일을 넣지 않은 face면 비어 있다. 오류:
// 문서에 없는 객체나 FontFace가 아님(ObjectRegistry::Resolve의 오류).
//
// 사용 예:
//   auto source = ReadFontFaceSource(document, face);
//   if (source && !source.Value().IsEmpty()) { … }
Result<BulkDataRef> ReadFontFaceSource(const EditDocument& document, ObjectHandle face) noexcept;

} // namespace rocks::editor
