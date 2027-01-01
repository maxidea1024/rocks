#pragma once

#include <Core/Text/StringView.h>

namespace rocks {
class RingLogSink;
class TypeRegistry;
} // namespace rocks

namespace rocks::editor {

class AgentViewPainter;
class EditorAssetSession;
class EditorLevelSession;
class ShellTryoutState;

// 도구가 보는 에디터다. 셸이 붙기 전이나 떨어진 뒤에는 모두 null이다.
struct AgentEditor {
    EditorLevelSession* levels = nullptr;
    EditorAssetSession* assets = nullptr;
    TypeRegistry* types = nullptr;
    const ShellTryoutState* tryout = nullptr;
    // 로그 도구가 읽는 기록이다. 모듈이 등록한 것이라 셸과 상관없이 산다.
    RingLogSink* log = nullptr;
    // 그림을 그리는 쪽이다. 셸과 상관없이 산다.
    AgentViewPainter* painter = nullptr;
};

} // namespace rocks::editor
