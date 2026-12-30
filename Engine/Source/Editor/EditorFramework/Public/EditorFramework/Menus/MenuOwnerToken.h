#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class MenuRegistry;

// 메뉴 등록 소유자 손잡이다(Docs/Design/RocksStrata 25장 STD72 — UE FToolMenuOwner +
// UnregisterOwner). MenuRegistry::CreateOwner가 만든다. 등록 API에 넘기고, 놓으면(Reset·소멸) 그
// 소유자의 메뉴 등록·묶음·항목·동적 묶음을 모두 뺀다. 채우는 중에 놓으면 채우기가 끝난 뒤 뺀다.
// 옮길 수 있고 복사할 수 없다.
//
// 수명: 메뉴 등록부(셸 모듈 수명)보다 먼저 끝나야 한다 — 기능 모듈이 셸 모듈보다 먼저 내려간다.
// 소유 스레드에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API MenuOwnerToken {
public:
    MenuOwnerToken() noexcept = default;
    MenuOwnerToken(MenuOwnerToken&& other) noexcept;
    MenuOwnerToken& operator=(MenuOwnerToken&& other) noexcept;
    MenuOwnerToken(const MenuOwnerToken&) = delete;
    MenuOwnerToken& operator=(const MenuOwnerToken&) = delete;
    ~MenuOwnerToken() noexcept;

    // 소유자를 쥐고 있는지다.
    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 소유자를 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class MenuRegistry;

    MenuOwnerToken(MenuRegistry& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    MenuRegistry* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
