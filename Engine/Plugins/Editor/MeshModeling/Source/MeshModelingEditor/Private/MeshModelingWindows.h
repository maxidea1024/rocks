#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletalMeshModelingLink;

// 메시 도구가 붙은 창들이다. 툴바의 단추가 자기 창을 여기서 찾는다. 모듈이 하나를 갖는다. 셸 UI
// 스레드 전용이다.
class MeshModelingWindows {
public:
    explicit MeshModelingWindows(Allocator& allocator) noexcept : windows_(allocator) {
    }

    MeshModelingWindows(const MeshModelingWindows&) = delete;
    MeshModelingWindows& operator=(const MeshModelingWindows&) = delete;

    bool IsEmpty() const noexcept {
        return windows_.IsEmpty();
    }

    // 오류: 할당 실패.
    Result<void> Add(const ui::DockManager& docks,
                     const SharedPtr<SkeletalMeshModelingLink>& link) noexcept;
    void Remove(const SkeletalMeshModelingLink& link) noexcept;
    // docks 창의 것이다(없으면 null).
    SharedPtr<SkeletalMeshModelingLink> Find(const ui::DockManager* docks) const noexcept;

private:
    struct Window {
        const ui::DockManager* docks = nullptr;
        SharedPtr<SkeletalMeshModelingLink> link{};
    };

    Array<Window> windows_;
};

} // namespace rocks::editor
