#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class Allocator;
class TypeRegistry;
class World;
} // namespace rocks

namespace rocks::editor {

class EditCommands;
class WorldCommands;
class WorldDocument;

// 패널이 보고 고치는 World다(Docs/Design/RocksStrata/54-TryoutWorldViews.ko.md STD370). Outliner,
// Inspector, 레벨 viewport는 어느 World인지 묻지 않고 이 인터페이스로만 다룬다. 편집 레벨
// (EditorLevelSession)이 그 하나다. 레벨 파일에 닿는 일(열기·저장·닫기)은 여기에 없다.
//
// 도는 게임의 World(TryoutWorldSource)도 같은 인터페이스다. 그 문서에는 문(EditDocument::Gate)이
// 있어 값만 고칠 수 있다.
//
// World가 바뀌면 관찰자에게 OnWorldReleasing과 OnWorldChanged를 차례로 알린다. 그 사이가 아니면
// GetWorld·Document·Level이 준 것은 다음 OnWorldReleasing까지 유효하다. 게임 스레드 전용이다.
//
// 사용 예:
//   if (WorldDocument* document = source.Document(); document != nullptr) {
//       CommandHeader header;
//       header.document = document->Id();
//       header.expectedRevision = document->Revision();
//       (void)source.Commands().Undo(header);
//   }
class ROCKS_EDITORBACKEND_API EditorWorldSource {
public:
    EditorWorldSource(const EditorWorldSource&) = delete;
    EditorWorldSource& operator=(const EditorWorldSource&) = delete;

    // 보고 고칠 World가 있는지다. 거짓이면 GetWorld와 Document는 null이다.
    virtual bool IsOpen() const noexcept = 0;
    virtual World* GetWorld() const noexcept = 0;
    virtual WorldDocument* Document() const noexcept = 0;
    // 새 Actor를 둘 Level이다(없으면 null 핸들).
    virtual ObjectHandle Level() const noexcept = 0;
    // World의 타입 Registry다(없으면 null).
    virtual TypeRegistry* Types() const noexcept = 0;

    // 문서를 고치는 명령이다. 열린 것이 없으면 문서를 찾지 못해 거부한다.
    virtual EditCommands& Commands() noexcept = 0;
    virtual WorldCommands& StructureCommands() noexcept = 0;

    // World가 바뀔 때마다 오르는 세대다.
    virtual uint64 Generation() const noexcept = 0;

    // 관찰자를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). RemoveListener까지 산다.
    Result<void> AddListener(EditorWorldSourceListener& listener) noexcept;
    void RemoveListener(EditorWorldSourceListener& listener) noexcept;

    // objects(보는 World의 Actor나 컴포넌트)에 레벨 viewport를 맞춰 달라고 관찰자에게
    // 알린다(Docs/Design/RocksStrata 47.6.1절 11 — UE MoveViewportCamerasToComponent). 컴포넌트가
    // 있으면 컴포넌트만 본다. 선택은 바꾸지 않는다. 열린 것이 없으면 아무 일도 없다.
    virtual void RequestFrame(Span<const ObjectHandle> objects) noexcept;
    // 지금 선택으로 RequestFrame을 부른다(37.15절 3 — Outliner의 두 번 누르기).
    void RequestFrameSelection() noexcept;

    // objects(보는 World의 객체)의 속성을 보여 달라고 관찰자에게 알린다(Docs/Design/RocksStrata
    // 51.7절 — UE FPropertyEditorModule::UpdatePropertyViews). 편집 모드가 자기 선택을 Inspector에
    // 보일 때 쓴다. Actor와 컴포넌트가 있으면 그것만 보이고, 없으면 나머지 객체(Actor가 가진 하위
    // 객체 등)를 보인다. 선택은 그대로이고, 다음에 선택이 바뀌면 Inspector는 다시 그 선택을
    // 보인다. 보일 것이 없으면 지금 선택으로 돌아간다. 열린 것이 없으면 아무 일도 없다.
    //
    // 사용 예(지형 모드가 고른 component를 보일 때):
    //   source.RequestInspect(selectedComponents.View());
    virtual void RequestInspect(Span<const ObjectHandle> objects) noexcept;

protected:
    explicit EditorWorldSource(Allocator& allocator) noexcept;
    ~EditorWorldSource() = default;

    void NotifyWorldReleasing() noexcept;
    void NotifyWorldChanged() noexcept;
    void NotifyWorldAdvanced(bool structureChanged) noexcept;

private:
    Array<EditorWorldSourceListener*> worldListeners_;
};

} // namespace rocks::editor
