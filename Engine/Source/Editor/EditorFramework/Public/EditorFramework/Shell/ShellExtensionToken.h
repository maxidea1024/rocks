#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class ShellExtensions;

// 셸 확장 등록 하나의 손잡이다(Docs/Design/RocksStrata 22.2절 STD46). 기능 모듈이 Startup에서 받아
// 쥐고 Shutdown에서 놓는다(Reset 또는 소멸). 놓으면 그 패널을 닫고 등록부·Window 메뉴에서 뺀다.
// 옮길 수 있고 복사할 수 없다.
//
// 수명: 셸 확장 등록부(ShellExtensions — 셸 모듈 수명)보다 먼저 끝나야 한다. 기능 모듈이 셸 모듈에
// 의존하므로 모듈 종료 순서가 이를 지킨다. 소유 스레드(로더·UI 스레드)에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API ShellExtensionToken {
public:
    ShellExtensionToken() noexcept = default;
    ShellExtensionToken(ShellExtensionToken&& other) noexcept;
    ShellExtensionToken& operator=(ShellExtensionToken&& other) noexcept;
    ShellExtensionToken(const ShellExtensionToken&) = delete;
    ShellExtensionToken& operator=(const ShellExtensionToken&) = delete;
    ~ShellExtensionToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return extensions_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class ShellExtensions;

    ShellExtensionToken(ShellExtensions& extensions, uint64 handle) noexcept
        : extensions_(&extensions), handle_(handle) {
    }

    ShellExtensions* extensions_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
