#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class AssetKindRegistry;

// 에셋 종류 등록 하나의 손잡이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD146). 등록한 쪽이
// 쥐고 끝날 때 놓는다(Reset 또는 소멸). 놓으면 그 종류가 등록부에서 빠진다. 옮길 수 있고 복사할 수
// 없다.
//
// 수명: 등록부보다 먼저 끝나야 한다. 소유 스레드(UI 스레드)에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API AssetKindToken {
public:
    AssetKindToken() noexcept = default;
    AssetKindToken(AssetKindToken&& other) noexcept;
    AssetKindToken& operator=(AssetKindToken&& other) noexcept;
    AssetKindToken(const AssetKindToken&) = delete;
    AssetKindToken& operator=(const AssetKindToken&) = delete;
    ~AssetKindToken() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class AssetKindRegistry;

    AssetKindToken(AssetKindRegistry& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    AssetKindRegistry* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
