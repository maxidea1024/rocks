#pragma once

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ObjectAccessContext.h>
#include <World/ActorObserver.h>

namespace rocks::editor {

// 도는 게임의 World를 에디터 패널에 보이는 소스다(Docs/Design/RocksStrata/
// 54-TryoutWorldViews.ko.md STD370). 문서는 World와 함께 생기고 사라지며 자기 undo 기록을 갖는다.
// 값만 고칠 수 있다(구조 명령은 거부된다 — STD373). 고치는 명령은 session의 문을 지난다(세션이
// 바쁘면 Busy).
//
// 사용 예(셸 Tryout):
//   world_.Follow(currentWorld);     // 게임 프레임마다 그 밖에서. 돌지 않으면 null
//   world_.Release(world);           // EngineLoopHooks::OnWorldEnding에서
//
// 수명: session보다 먼저 없어진다. 셸 UI 스레드 전용이다.
class TryoutWorldSource final : public EditorWorldSource, private EditDocumentGate {
public:
    TryoutWorldSource(Allocator& allocator, EditDocumentGate& session) noexcept;
    // 열린 문서가 있으면 알리지 않고 닫는다.
    ~TryoutWorldSource();

    // world(없으면 null)를 따라간다. 게임 프레임이 끝날 때마다 그 밖에서 부른다. 새 World면 문서를
    // 열고 OnWorldChanged를, 보던 World면 죽은 선택을 빼고 OnWorldAdvanced를 알린다. 문서를 열지
    // 못하면 Error를 남기고 그 World는 다시 시도하지 않는다.
    void Follow(World* world) noexcept;

    // world가 끝나기 전에 문서를 놓는다(보던 World가 아니면 다시 열지 않게 기억만 한다). 게임
    // 프레임 안에서도 부른다. OnWorldChanged는 다음 Follow가 알린다.
    void Release(World& world) noexcept;

    bool IsOpen() const noexcept override {
        return static_cast<bool>(document_);
    }

    World* GetWorld() const noexcept override {
        return world_;
    }

    WorldDocument* Document() const noexcept override {
        return document_.Get();
    }

    // 게임 맵의 Level이다. 맵 없이 연 World면 영구 Level이다.
    ObjectHandle Level() const noexcept override;
    TypeRegistry* Types() const noexcept override;

    EditCommands& Commands() noexcept override {
        return commands_;
    }

    WorldCommands& StructureCommands() noexcept override {
        return structure_;
    }

    uint64 Generation() const noexcept override {
        return generation_;
    }

private:
    // EditDocumentGate
    Result<void> Enter() noexcept override;
    void Leave() noexcept override;

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;

    Result<void> Open(World& world) noexcept;
    // 문서를 떼고 놓는다(알리지 않는다).
    void CloseDocument() noexcept;

    Allocator& allocator_;
    EditDocumentGate& session_;
    EditDocuments documents_;
    EditCommands commands_;
    WorldCommands structure_;
    UniquePtr<WorldDocument> document_;
    World* world_ = nullptr;
    // 새 World가 앞 World와 같은 주소를 쓸 수 있어 문맥 id도 함께 본다.
    ContextId context_{};
    // 끝나고 있거나 문서를 열지 못한 World다(다시 열지 않는다).
    ContextId skipped_{};
    uint64 generation_ = 0;
    bool structureChanged_ = false;
    bool changePending_ = false;
    // 문서를 놓는 중이다. 세션 안일 수 있으므로 문을 거치지 않는다.
    bool releasing_ = false;
};

} // namespace rocks::editor
