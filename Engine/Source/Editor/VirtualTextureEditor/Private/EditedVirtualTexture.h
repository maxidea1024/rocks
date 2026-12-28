#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// texture의 값을 에디터 패키지에서 읽는다(Docs/Design/VirtualTexture 9.1.1절). 볼륨이 읽은 것이
// 아니므로 방금 만든 볼륨의 것도 있고, 저장하지 않은 편집도 보인다. World 객체를 빌리지 않은
// 자리에서 부른다. 오류: 패키지를 열 수 없거나 가상 텍스처가 아님, 만들 수 없는 값이면
// InvalidArgument.
Result<RuntimeVirtualTextureValues> ReadEditedVirtualTexture(EditorPackageSet& packages,
                                                             AssetId texture) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
