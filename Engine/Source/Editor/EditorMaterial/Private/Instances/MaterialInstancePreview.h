#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Preview/MaterialPreview.h"

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
} // namespace rocks

namespace rocks::editor {

// 인스턴스의 미리보기가 쓸 값이다(Docs/Design/MaterialEditor 15.5절 8). 메시는 인스턴스의 것이고,
// 없으면 부모 사슬에서 처음 만나는 것이다. 도메인은 사슬 끝 머티리얼의 것이다. 부모가 없으면
// NoParent, 사슬을 끝까지 읽지 못하면 MissingParent다. 열린 객체의 지금 값을 읽으므로 저장하지 않은
// 편집도 본다. 소유 스레드 전용이다.
//
// 사용 예(프레임마다):
//   preview.SetValues(ReadMaterialInstancePreview(packages, instance));
MaterialPreviewValues ReadMaterialInstancePreview(EditorPackageSet& packages,
                                                  ObjectHandle instance) noexcept;

// instance의 부모 에셋이다. 부모가 없으면 null id다. 오류: 객체를 읽지 못함, 부모의 패키지가 열려
// 있지 않음 NotFound.
Result<AssetId> ReadMaterialInstanceParent(EditorPackageSet& packages,
                                           ObjectHandle instance) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
