#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class MeshToolRegistry;

// 메시 도구 등록 하나의 손잡이다(Docs/Design/MeshModeling 2.2절). 모듈이 Startup에서 받아 쥐고
// Shutdown에서 놓는다(Reset 또는 소멸). 놓으면 켜진 그 도구가 모든 창에서 취소된 뒤 목록에서
// 빠진다. 옮길 수 있고 복사할 수 없다.
//
// 수명: 등록부보다 먼저 놓는다. 도구의 함수 안에서는 놓지 않는다(Fatal). 셸 UI 스레드 전용이다.
class ROCKS_MESHMODELINGTOOLS_API MeshToolToken {
public:
    MeshToolToken() noexcept = default;
    MeshToolToken(MeshToolToken&& other) noexcept;
    MeshToolToken& operator=(MeshToolToken&& other) noexcept;
    MeshToolToken(const MeshToolToken&) = delete;
    MeshToolToken& operator=(const MeshToolToken&) = delete;
    ~MeshToolToken() noexcept;

    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class MeshToolRegistry;

    MeshToolToken(MeshToolRegistry& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    MeshToolRegistry* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
