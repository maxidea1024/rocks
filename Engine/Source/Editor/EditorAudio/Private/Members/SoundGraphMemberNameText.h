#pragma once

#include <Localization/Text.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>

namespace rocks::editor {

// 받지 않은 멤버 이름의 까닭을 화면에 보일 글이다(None이면 빈 Text). 이름을 고치는 모든
// 자리(Members 탭, Details)가 같은 글을 쓴다.
Text SoundGraphMemberNameRejectText(soundgraph::SoundGraphMemberNameReject reject) noexcept;

} // namespace rocks::editor
