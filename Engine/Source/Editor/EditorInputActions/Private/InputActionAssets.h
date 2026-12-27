#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// id의 입력 액션을 편집 집합에서 연다(이미 열렸으면 그 객체). 연 패키지는 열어 둔다. 오류: 입력
// 액션이 아니면 TypeMismatch, 열기의 오류. 소유 스레드 전용이다.
//
// 사용 예:
//   auto action = OpenInputAction(session.Packages(), chosen);
Result<ObjectHandle> OpenInputAction(EditorPackageSet& packages, AssetId id) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
