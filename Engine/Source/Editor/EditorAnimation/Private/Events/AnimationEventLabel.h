#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AnimationEventEditing;

// 화면에 보일 이벤트의 이름이다. 이름이 없으면 종류의 이름, 그것도 없으면 "None"이다. event는
// Draft의 자리다. 없는 자리면 "None"이다.
Text AnimationEventLabel(const AnimationEventEditing& editing, uint32 event) noexcept;
// 이미 구한 이름이나 종류의 글로 만든다. 비었으면 "None"이다. 클립의 이벤트에 쓴다.
Text AnimationEventLabel(Text&& name) noexcept;

} // namespace rocks::editor
