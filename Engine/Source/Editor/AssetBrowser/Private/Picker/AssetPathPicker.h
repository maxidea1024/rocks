#pragma once

#include "../Model/AssetBrowserModel.h"
#include "../Views/AssetBrowserRowHost.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/PathPickerConfig.h>
#include <UiCore/Element.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class EditableTextBox;
class TextLabel;
class TreeView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class AssetPathFolderSource;
class EditorAssetSession;

// 경로 선택기다(Docs/Design/RocksStrata 38장 세부 5 — UE SDlgPickPath·SDlgPickAssetPath의 내용):
// [폴더 트리(쓸 수 있는 콘텐츠만)] / 이름 방식이면 [Name 이름 상자] / [오류 줄]. 트리 행은 Asset
// Browser 폴더 행이고 이름 편집·끌어 놓기는 없다. 고른 경로(폴더 또는 `<폴더>/<이름>`)와 OK 가능
// 여부를 onChanged로, 이름 상자 Enter·폴더 두 번 누르기를 onConfirmed로 알린다. 셸 경로 선택기
// 공장(ShellAssetBrowsing::OpenPathDialog)이 만들어 대화상자에 담는다.
//
// 색인 Revision이 바뀌면 배치 때 모델을 다시 만들고 고른 폴더를 경로로 다시 찾는다(사라졌으면
// 가장 가까운 조상).
//
// 사용 예(공장):
//   auto picker = SharedPtr<AssetPathPicker>::TryMake(allocator, allocator, session, types, kinds,
//                                                     shaper);
//   if (auto ready = picker.Value()->Initialize(Move(config)); !ready) { return ready; }
//
// 수명: 세션·형식 등록부·종류 등록부·셰이퍼는 이 객체보다 오래 산다. UI 스레드 전용이다.
class AssetPathPicker final : public ui::Element, public AssetBrowserRowHost {
    ROCKS_UI_ELEMENT(AssetPathPicker, ui::Element)

public:
    AssetPathPicker(Allocator& allocator, EditorAssetSession& session, TypeRegistry* types,
                    const AssetKindRegistry* kinds, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetPathPicker() noexcept override;

    // 부품을 만들고 모델을 지은 뒤 처음 폴더·이름을 두고 처음 값을 알린다. 오류: 두 번 부르면
    // AlreadyExists, 빈 shaper InvalidArgument, 할당 실패, 부품 오류(모델 만들기 실패는 Warning과
    // 빈 트리).
    Result<void> Initialize(PathPickerConfig&& config) noexcept;

    // 지금 고른 경로다(폴더 방식은 폴더, 이름 방식은 `<폴더>/<이름>` — 폴더가 없으면 빈 값).
    StringView ChosenPath() const noexcept {
        return chosen_.View();
    }

    // 지금 경로로 OK할 수 있는지다.
    bool IsReady() const noexcept {
        return ready_;
    }

    // 지금 고른 폴더의 논리 경로다(없으면 빈 값).
    StringView SelectedFolder() const noexcept;
    // 지금 오류 줄 문구다(없으면 빈 Text — 시험).
    const Text& ErrorMessage() const noexcept {
        return error_;
    }

    // 폴더를 경로로 고른다(트리를 그 조상까지 펼친다). 색인에 없으면 가장 가까운 조상(없으면 /Game
    // 뿌리)을 고르고 NotFound다(고른 것은 바뀐다).
    Result<void> SelectFolder(StringView path) noexcept;
    // 이름을 바꾼다(이름 상자 글과 같은 길 — 시험·쓰는 쪽). 이름 방식이 아니면 InvalidArgument다.
    Result<void> SetName(StringView name) noexcept;
    // 확정한다(이름 상자 Enter와 같다 — onConfirmed).
    void Confirm() noexcept;
    // 보이는 폴더 트리 뿌리 수다(시험 — /Engine이 없음을 본다).
    uint32 VisibleRootCount() const noexcept;
    // 이 코드를 담은 모듈의 수명 테이블이다(셸 공장이 준다).
    void KeepModule(ModuleLease lease) noexcept {
        lease_ = Move(lease);
    }

    // 초점을 받으면 이름 방식은 이름 상자로, 폴더 방식은 트리로 넘긴다.
    SharedPtr<ui::Element> FocusDelegate() const noexcept override;

    // AssetBrowserRowHost다(폴더 행만 쓴다 — 자산 행·이름 편집·끌기 없음).
    const AssetBrowserModel& Model() const noexcept override {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override {
        return shaper_;
    }

    Allocator& RowAllocator() const noexcept override {
        return allocator_;
    }

    const AssetKindRegistry* Kinds() const noexcept override {
        return nullptr;
    }

    AssetId AssetIdOf(uint64) const noexcept override {
        return AssetId{};
    }

    Span<const uint64> Shown() const noexcept override {
        return {};
    }

    StringView FolderLabel(uint32 folder) const noexcept override;
    StringView FolderTypeName() const noexcept override;
    Text TypeText(const AssetBrowserType& type) const noexcept override;
    StringView TypeLabel(const AssetBrowserType& type) const noexcept override;
    ui::ListView* AssetView() const noexcept override;
    ui::HeaderRow* Header() const noexcept override;
    bool ValidateName(uint64 key, StringView name, Text& error) const noexcept override;
    void CommitRename(uint64 key, StringView name, ui::TextCommitReason reason) noexcept override;
    ui::DragOverReply DragOverFolder(uint64 key, const ui::DragEvent& event) noexcept override;
    void LeaveFolder(const ui::DragEvent& event) noexcept override;
    bool DropOnFolder(uint64 key, const ui::DragEvent& event) noexcept override;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;

private:
    Result<void> BuildParts() noexcept;
    // 모델을 다시 만들고 고른 폴더를 경로로 다시 찾는다.
    void Rebuild() noexcept;
    void RebuildIfStale() noexcept;
    // 뿌리 이름("Content")을 지금 문맥으로 푼다(바뀌었으면 참).
    bool ResolveRootLabel() noexcept;
    // 트리 고름이 바뀌었다(폴더 경로를 쥐고 다시 판정한다).
    void HandleFolderSelected() noexcept;
    // 경로·OK 가능·오류 줄을 다시 정하고 바뀌었으면 onChanged로 알린다.
    void Evaluate(bool notify) noexcept;
    // 가장 가까운 있는 조상 폴더 번호다(없으면 /Game 뿌리, 그것도 없으면 AssetBrowserNoFolder).
    uint32 FindNearestFolder(StringView path) const noexcept;
    // folder를 트리에서 고르고 조상을 펼친다.
    Result<void> SelectFolderIndex(uint32 folder) noexcept;

    // 먼저 두어 마지막에 놓는다(부품이 모두 풀린 뒤).
    ModuleLease lease_{};
    Allocator& allocator_;
    EditorAssetSession& session_;
    TypeRegistry* types_;
    const AssetKindRegistry* kinds_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetBrowserModel model_;
    PathPickerMode mode_ = PathPickerMode::Folder;
    PathPickerChanged onChanged_{};
    Delegate<void()> onConfirmed_{};
    // 고른 폴더 경로·이름·결과 경로·뿌리 이름이다.
    String folder_;
    String name_;
    String chosen_;
    String rootLabel_;
    Text error_{};
    bool ready_ = false;
    SharedPtr<AssetPathFolderSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::EditableTextBox> nameBox_;
    SharedPtr<ui::TextLabel> errorLabel_;
    // 코드가 트리를 고르는 중인지다(고름 알림을 무시한다).
    bool selecting_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
