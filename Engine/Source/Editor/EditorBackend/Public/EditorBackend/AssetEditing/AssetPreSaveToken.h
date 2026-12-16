#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class AssetPreSaveHooks;

// 저장 전 hook 등록 하나의 손잡이다(Docs/Design/MaterialEditor 5.4절). 놓으면(Reset·소멸) 표에서
// 그 hook을 뗀다. 옮길 수 있고 복사할 수 없다.
//
// 수명: 표(AssetPreSaveHooks)보다 먼저 끝나야 한다. 소유 스레드에서만 쓴다.
class ROCKS_EDITORBACKEND_API AssetPreSaveToken {
public:
    AssetPreSaveToken() noexcept = default;
    AssetPreSaveToken(AssetPreSaveToken&& other) noexcept;
    AssetPreSaveToken& operator=(AssetPreSaveToken&& other) noexcept;
    AssetPreSaveToken(const AssetPreSaveToken&) = delete;
    AssetPreSaveToken& operator=(const AssetPreSaveToken&) = delete;
    ~AssetPreSaveToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return hooks_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class AssetPreSaveHooks;

    AssetPreSaveToken(AssetPreSaveHooks& hooks, uint64 handle) noexcept
        : hooks_(&hooks), handle_(handle) {
    }

    AssetPreSaveHooks* hooks_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
