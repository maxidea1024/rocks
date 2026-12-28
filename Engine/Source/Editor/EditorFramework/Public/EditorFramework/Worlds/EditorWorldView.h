#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorFramework/Worlds/EditorWorldChoice.h>

namespace rocks::editor {

// 편집 World와 도는 게임들의 World 가운데 보일 하나를 고르는 소스다(Docs/Design/RocksStrata/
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
//   (void)view.AddTryout(secondPlayer);                // 플레이어가 더 있으면
//   view.Choose(EditorWorldChoice::Tryout, 1);         // 둘째 플레이어의 World에 고정한다
//
// 수명: 소스들보다 먼저 없어진다. 게임 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API EditorWorldView final : public EditorWorldSource,
                                                        private EditorWorldSourceListener {
public:
    // editor는 편집 레벨, tryout은 주 플레이어의 게임 World다.
    EditorWorldView(Allocator& allocator, EditorWorldSource& editor,
                    EditorWorldSource& tryout) noexcept;
    ~EditorWorldView();

    // 소스들을 듣기 시작한다. 오류: 두 번 부르면 AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Initialize() noexcept;

    // 다른 플레이어의 게임 World를 더한다(Docs/Design/RocksStrata 57.4절 10). 번호는 더한
    // 차례로 1부터다. 더한 소스는 빼지 않는다. 알림 안에서 부르지 않는다. 오류: 이미 더함
    // AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> AddTryout(EditorWorldSource& tryout) noexcept;

    // 볼 World를 고른다. player는 Tryout일 때 볼 플레이어의 번호다(0이 주 플레이어). 알림 안에서
    // 부르지 않는다. 고른 값은 저장하지 않는다. 그 플레이어의 World가 없으면 Tryout을 고를 수
    // 없다(무시한다).
    void Choose(EditorWorldChoice choice, usize player = 0) noexcept;

    EditorWorldChoice Choice() const noexcept {
        return choice_;
    }

    // Choice가 Tryout일 때 고른 플레이어의 번호다.
    usize ChosenPlayer() const noexcept {
        return chosenPlayer_;
    }

    // 지금 게임 World를 보이는지다. TryoutOnly면 도는 World가 없어도 참이다(IsOpen은 거짓).
    bool ShowsTryout() const noexcept {
        return current_ != &editor_;
    }

    // 지금 보이는 게임의 플레이어 번호다(편집 World를 보이면 0).
    usize ShownPlayer() const noexcept;

    EditorWorldSource& EditorSource() const noexcept {
        return editor_;
    }

    // 주 플레이어의 소스다.
    EditorWorldSource& TryoutSource() const noexcept {
        return tryout_;
    }

    // 더한 소스까지의 수다(1 이상). 돌지 않는 플레이어도 센다.
    usize TryoutCount() const noexcept {
        return others_.Size() + 1;
    }

    EditorWorldSource& TryoutSourceAt(usize player) const noexcept {
        return player == 0 ? tryout_ : *others_[player - 1];
    }

    // 이번 Tryout에서 함께 도는 플레이어의 수다. 둘 이상이면 World의 글에 번호를 붙인다. 맵을
    // 옮기는 게임이 있어도 그대로다.
    usize PlayerCount() const noexcept {
        return playerCount_;
    }

    // 셸이 Tryout을 시작할 때 정한다(ShellTryout).
    void SetPlayerCount(usize count) noexcept {
        playerCount_ = count;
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

    void RequestInspect(Span<const ObjectHandle> objects) noexcept override {
        current_->RequestInspect(objects);
    }

private:
    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;
    void OnFrameRequested(EditorWorldSource& source,
                          Span<const ObjectHandle> objects) noexcept override;
    void OnInspectRequested(EditorWorldSource& source,
                            Span<const ObjectHandle> objects) noexcept override;
    void OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept override;

    EditorWorldSource& Pick() const noexcept;
    // 보일 소스를 next로 바꾸고 알린다.
    void Show(EditorWorldSource& next) noexcept;

    EditorWorldSource& editor_;
    EditorWorldSource& tryout_;
    // 둘째 플레이어부터다.
    Array<EditorWorldSource*> others_;
    EditorWorldSource* current_;
    uint64 generation_ = 0;
    EditorWorldChoice choice_ = EditorWorldChoice::Auto;
    usize chosenPlayer_ = 0;
    usize playerCount_ = 1;
    // 지금 소스가 World를 놓는다고 이미 알렸다(OnWorldReleasing부터 OnWorldChanged까지).
    bool releasing_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
