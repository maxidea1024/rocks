#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorMesh/MeshEditorExtensionDesc.h>
#include <EditorMesh/MeshEditorExtensionToken.h>

namespace rocks::editor {

// 스킨 메시 편집기의 확장 목록이다(Docs/Design/MeshModeling 4.1절). 모듈이 하나를 갖고, 창을 열 때
// 여기의 확장을 만든다. 토큰보다 오래 산다: 남은 토큰이 있으면 소멸자가 Fatal이다. UI 스레드
// 전용이다.
class MeshEditorExtensionRegistry final {
public:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator) {
        }

        // 맨 먼저 선언해 make가 부서진 뒤에 놓는다.
        ModuleLease lease{};
        uint64 handle = 0;
        String name;
        Delegate<Result<UniquePtr<MeshEditorExtension>>(Allocator&, MeshEditorHost&)> make{};
    };

    explicit MeshEditorExtensionRegistry(Allocator& allocator) noexcept;
    ~MeshEditorExtensionRegistry() noexcept;

    MeshEditorExtensionRegistry(const MeshEditorExtensionRegistry&) = delete;
    MeshEditorExtensionRegistry& operator=(const MeshEditorExtensionRegistry&) = delete;

    // 오류는 MeshEditorModuleApi::RegisterSkeletalExtension과 같다.
    Result<MeshEditorExtensionToken> Register(MeshEditorExtensionDesc&& desc) noexcept;

    // 등록을 놓을 때마다 부른다. 그 등록의 코드는 돌아올 때까지 산다. 열린 창에서 확장을 뺀다.
    void SetOnRemoved(Delegate<void(uint64 handle)>&& removed) noexcept;

    // 등록한 차례다.
    Span<const UniquePtr<Entry>> Entries() const noexcept {
        return entries_.View();
    }

private:
    friend class MeshEditorExtensionToken;

    void Release(uint64 handle) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
    Delegate<void(uint64)> removed_{};
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
