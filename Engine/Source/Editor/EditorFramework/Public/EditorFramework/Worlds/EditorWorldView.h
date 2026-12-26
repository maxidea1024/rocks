#pragma once

#include <Base/Compiler.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorFramework/Worlds/EditorWorldChoice.h>

namespace rocks::editor {

// 편집 World와 Tryout World 가운데 보일 하나를 고르는 소스다(Docs/Design/RocksStrata/
// 54-TryoutWorldViews.ko.md STD371 — UE FActorMode::ChooseRepresentingWorld). 패널은 이것을
// EditorWorldSource로 쓴다. 보일 World가 바뀌면 패널은 World가 새로 열린 것과 같은 알림
// (OnWorldReleasing, OnWorldChanged)을 받는다. 앞 World의 문서와 선택은 그 소스에 그대로 남아
// 돌아오면 다시 보인다.
//
// 사용 예:
//   EditorWorldView view(allocator, levels, tryoutWorld);
//   (void)view.Initialize();
//   (void)view.AddListener(outliner);                  // Tryout이 시작되면 저절로 바뀐다
//   view.Choose(EditorWorldChoice::Editor);            // 편집 World에 고정한다
//
// 수명: 두 소스보다 먼저 없어진다. 게임 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API EditorWorldView final : public EditorWorldSource,
                                                        private EditorWorldSourceListener {
public:
    // editor는 편집 레벨, tryout은 도는 게임의 World다.
    EditorWorldView(Allocator& allocator, EditorWorldSource& editor,
                    EditorWorldSource& tryout) noexcept;
    ~EditorWorldView();

    // 두 소스를 듣기 시작한다. 오류: 두 번 부르면 AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Initialize() noexcept;

    // 볼 World를 고른다. 알림 안에서 부르지 않는다. 고른 값은 저장하지 않는다. Tryout World가
    // 없으면 Tryout을 고를 수 없다(무시한다).
    void Choose(EditorWorldChoice choice) noexcept;

    EditorWorldChoice Choice() const noexcept {
        return choice_;
    }

    // 지금 Tryout World를 보이는지다. TryoutOnly면 도는 World가 없어도 참이다(IsOpen은 거짓).
    bool ShowsTryout() const noexcept {
        return current_ == &tryout_;
    }

    EditorWorldSource& EditorSource() const noexcept {
        return editor_;
    }

    EditorWorldSource& TryoutSource() const noexcept {
        return tryout_;
    }

    bool IsOpen() const noexcept override {
        return current_->IsOpen();
    }

    World* GetWorld() const noexcept override {
        return current_->GetWorld();
    }

    WorldDocument* Document() const noexcept override {
        return current_->Document();
    }

    ObjectHandle Level() const noexcept override {
        return current_->Level();
    }

    TypeRegistry* Types() const noexcept override {
        return current_->Types();
    }

    EditCommands& Commands() noexcept override {
        return current_->Commands();
    }

    WorldCommands& StructureCommands() noexcept override {
        return current_->StructureCommands();
    }

    uint64 Generation() const noexcept override {
        return generation_;
    }

    // 지금 소스에 부탁한다. 그 소스를 보는 다른 view(레벨 viewport)도 듣는다.
    void RequestFrame(Span<const ObjectHandle> objects) noexcept override {
        current_->RequestFrame(objects);
    }

private:
    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;
    void OnFrameRequested(EditorWorldSource& source,
                          Span<const ObjectHandle> objects) noexcept override;
    void OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept override;

    EditorWorldSource& Pick() const noexcept;
    // 보일 소스를 next로 바꾸고 알린다.
    void Show(EditorWorldSource& next) noexcept;

    EditorWorldSource& editor_;
    EditorWorldSource& tryout_;
    EditorWorldSource* current_;
    uint64 generation_ = 0;
    EditorWorldChoice choice_ = EditorWorldChoice::Auto;
    // 지금 소스가 World를 놓는다고 이미 알렸다(OnWorldReleasing부터 OnWorldChanged까지).
    bool releasing_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
