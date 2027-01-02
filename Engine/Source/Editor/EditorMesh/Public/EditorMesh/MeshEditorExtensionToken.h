#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class MeshEditorExtensionRegistry;

// 메시 편집기 확장 등록 하나의 손잡이다(Docs/Design/MeshModeling 4.1절). 모듈이 Startup에서 받아
// 쥐고 Shutdown에서 놓는다(Reset 또는 소멸). 놓으면 열린 창마다 그 탭을 빼고 확장을 부순다. 옮길 수
// 있고 복사할 수 없다.
//
// 수명: EditorMesh 모듈이 내려가기 전에 놓는다. 확장의 함수 안에서는 놓지 않는다. 셸 UI 스레드
// 전용이다.
class ROCKS_EDITORMESH_API MeshEditorExtensionToken {
public:
    MeshEditorExtensionToken() noexcept = default;
    MeshEditorExtensionToken(MeshEditorExtensionToken&& other) noexcept;
    MeshEditorExtensionToken& operator=(MeshEditorExtensionToken&& other) noexcept;
    MeshEditorExtensionToken(const MeshEditorExtensionToken&) = delete;
    MeshEditorExtensionToken& operator=(const MeshEditorExtensionToken&) = delete;
    ~MeshEditorExtensionToken() noexcept;

    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class MeshEditorExtensionRegistry;

    MeshEditorExtensionToken(MeshEditorExtensionRegistry& registry, uint64 handle) noexcept
        : registry_(&registry), handle_(handle) {
    }

    MeshEditorExtensionRegistry* registry_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
