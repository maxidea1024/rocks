#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AnimationEventEditing;

// 화면에 보일 이벤트의 이름이다. 이름이 없으면 종류의 이름, 그것도 없으면 "None"이다. event는
// Draft의 자리다. 없는 자리면 "None"이다.
Text AnimationEventLabel(const AnimationEventEditing& editing, uint32 event) noexcept;

} // namespace rocks::editor
