#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

// id의 대표 객체를 편집 집합에서 연다(이미 열렸으면 그 객체, 고친 값도 그대로다). 연 패키지는 열어
// 둔다. 오류: type(파생 포함)이 아니면 TypeMismatch, 열기의 오류. 소유 스레드 전용이다.
//
// 사용 예:
//   auto effect = OpenAssetObject(session.Packages(), id, ObjectTypeIdOf<HapticEffectAsset>());
Result<ObjectHandle> OpenAssetObject(EditorPackageSet& packages, AssetId id, TypeId type) noexcept;

// id의 입력 액션을 연다(OpenAssetObject).
//
// 사용 예:
//   auto action = OpenInputAction(session.Packages(), chosen);
Result<ObjectHandle> OpenInputAction(EditorPackageSet& packages, AssetId id) noexcept;

// 화면에 보일 에셋의 이름이다(논리 경로의 끝). 색인에 없으면 빈 Text다. session은 열려 있어야 한다.
Text AssetNameText(EditorAssetSession& session, AssetId id) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
