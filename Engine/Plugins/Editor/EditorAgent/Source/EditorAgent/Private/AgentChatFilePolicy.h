#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// "Accept edits"에서 묻지 않고 고치게 할 파일인지다. 프로젝트 안의 글 파일만이다. 에디터나
// 에이전트가 무엇을 실행할지 정하는 파일, 저장소의 속, 에디터가 만드는 파일은 아니다.
//
// project는 절대 경로다. path가 상대 경로이거나 ".."이 있으면 거짓이다.
bool AgentChatMayEditFile(StringView path, StringView project) noexcept;

} // namespace rocks::editor
