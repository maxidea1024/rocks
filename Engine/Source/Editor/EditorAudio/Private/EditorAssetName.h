#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 화면에 보일 에셋 이름(논리 경로의 끝)을 out에 넣는다. 대표 에셋은 객체 이름이 비어 있어 경로가
// 이름이다. 아직 저장하지 않은 새 에셋은 첫 저장의 경로를 쓴다. 찾지 못하면 out이 빈다. 오류: 경로
// 해석과 할당의 오류.
//
// 사용 예:
//   String name(allocator);
//   if (ReadAssetName(set, id, name) && !name.IsEmpty()) { /* name.View() */ }
Result<void> ReadAssetName(const EditorPackageSet& packages, AssetId asset, String& out) noexcept;

// 열린 패키지의 객체 object가 든 에셋의 이름이다. 오류: 바깥 패키지를 찾는 오류, 위와 같다.
Result<void> ReadAssetName(EditorPackageSet& packages, ObjectHandle object, String& out) noexcept;

} // namespace rocks::editor
