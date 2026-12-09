#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class EditorCommands;

// 명령 셋 등록 손잡이다(Docs/Design/RocksStrata 26장 STD84). EditorCommands::RegisterSet이 만든다.
// 놓으면(Reset·소멸) 셋이 등록 목록과 바인딩 관리자에서 빠진다(사용자 덮어쓰기는 남는다). 옮길 수
// 있고 복사할 수 없다.
//
// 수명: 명령 등록부(셸 모듈 수명)보다 먼저 끝나야 한다 — 기능 모듈이 셸 모듈보다 먼저 내려간다.
// 셋은 토큰이 남은 동안 살아야 한다. 소유 스레드에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API CommandSetToken {
public:
    CommandSetToken() noexcept = default;
    CommandSetToken(CommandSetToken&& other) noexcept;
    CommandSetToken& operator=(CommandSetToken&& other) noexcept;
    CommandSetToken(const CommandSetToken&) = delete;
    CommandSetToken& operator=(const CommandSetToken&) = delete;
    ~CommandSetToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class EditorCommands;

    CommandSetToken(EditorCommands& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    EditorCommands* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
