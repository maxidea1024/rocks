#pragma once

#include <Core/Error.h>

namespace rocks::editor {

class EditorCommands;

// 명령 셋 목록 관찰자다(Docs/Design/RocksStrata 26장 26.5절 2 — Keyboard Shortcuts 표가 셋이 늘거나
// 줄면 다시 짓는다). 등록·놓기 뒤 부른다. 바인딩(단축키) 바뀜은 BindingManager::AddOnChanged로
// 본다.
class EditorCommandsListener {
public:
    virtual ~EditorCommandsListener() = default;

    virtual void OnCommandSetsChanged(EditorCommands& commands) noexcept = 0;

    // 바인딩이 바뀌어 사용자 단축키 파일을 쓴 결과다(27장 STD95 — 파일이 켜진 등록부만). 성공은
    // ErrorCode::None, 읽지 못한 파일로 막힌 쓰기는 Unsupported, 그 밖은 쓰기 오류다. 원인은
    // 등록부가 Warning으로 남긴다.
    virtual void OnKeyBindingsSaved(EditorCommands& commands, ErrorCode error) noexcept {
        (void)commands;
        (void)error;
    }
};

} // namespace rocks::editor
