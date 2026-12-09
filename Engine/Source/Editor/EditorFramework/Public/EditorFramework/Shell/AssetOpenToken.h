#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class AssetOpenRegistry;

// 에셋 여는 쪽 등록 하나의 손잡이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD62). 등록한
// 쪽이 쥐고 끝날 때 놓는다(Reset 또는 소멸). 놓으면 그 타입의 여는 쪽이 등록부에서 빠진다. 옮길 수
// 있고 복사할 수 없다.
//
// 수명: 등록부보다 먼저 끝나야 한다. 소유 스레드(UI 스레드)에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API AssetOpenToken {
public:
    AssetOpenToken() noexcept = default;
    AssetOpenToken(AssetOpenToken&& other) noexcept;
    AssetOpenToken& operator=(AssetOpenToken&& other) noexcept;
    AssetOpenToken(const AssetOpenToken&) = delete;
    AssetOpenToken& operator=(const AssetOpenToken&) = delete;
    ~AssetOpenToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class AssetOpenRegistry;

    AssetOpenToken(AssetOpenRegistry& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    AssetOpenRegistry* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
