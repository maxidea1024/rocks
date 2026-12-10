#pragma once

namespace rocks::editor {

class EditorCommands;

// 명령 셋 목록 관찰자다(Docs/Design/RocksStrata 26장 26.5절 2 — Keyboard Shortcuts 표가 셋이 늘거나
// 줄면 다시 짓는다). 등록·놓기 뒤 부른다. 바인딩(단축키) 바뀜은 BindingManager::AddOnChanged로
// 본다.
class EditorCommandsListener {
public:
    virtual ~EditorCommandsListener() = default;

    virtual void OnCommandSetsChanged(EditorCommands& commands) noexcept = 0;
};

} // namespace rocks::editor
