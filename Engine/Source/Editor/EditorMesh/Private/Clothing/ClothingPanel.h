#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Button;
class ComboButton;
class ExpandableArea;
class Splitter;
class StackPanel;
class Switcher;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ClothDataList;
class ClothDeformerSettings;
class ClothMaskList;
class ClothingState;
class EditorCommands;

// Clothing 탭의 내용이다(Docs/Design/MeshEditor 12.5절 — UE SClothPaintTab·SClothAssetSelector):
// 위에는 펼침 영역 셋(천 목록과 LOD 콤보, 마스크 목록과 더하기 단추, Mesh Proxy Deformer), 아래에는
// 고른 천의 Details다. 천을 고르지 않았으면 뒤의 두 영역이 접혀 없어지고 Details 자리에는 안내 글이
// 있다. 소유 스레드 전용이다.
class ClothingPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(ClothingPanel, ui::Element)

public:
    // details는 고른 천의 Details 요소다. onSynced는 상태를 화면에 맞춘 뒤 부른다(Details 배치가
    // 듣는다). commands는 이 요소보다 오래 산다(없어도 된다).
    struct Args {
        SharedPtr<ClothingState> state{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::Element> details{};
        Delegate<void()> onSynced{};
    };

    explicit ClothingPanel(Allocator& allocator) noexcept;
    ~ClothingPanel() noexcept override;

    // 화면을 짓고 상태를 듣기 시작한다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument,
    // 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 듣지 않는다. onSynced도 놓는다(창 내용을 놓을 때).
    void Disconnect() noexcept;

    ClothDataList* DataList() const noexcept;
    ClothMaskList* MaskList() const noexcept;
    ClothDeformerSettings* Deformer() const noexcept;
    ui::ComboButton* LodCombo() const noexcept;
    ui::Button* AddMaskButton() const noexcept;
    ui::ExpandableArea* MaskArea() const noexcept;
    ui::ExpandableArea* DeformerArea() const noexcept;
    // 천을 골랐으면 Details, 아니면 안내 글을 보이는 전환기다.
    ui::Switcher* DetailsSwitcher() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void Sync() noexcept;
    Result<void> BuildAreas(ui::StackPanel& areas) noexcept;
    Result<SharedPtr<ui::ExpandableArea>> MakeArea(const Text& title,
                                                   const SharedPtr<ui::Element>& control,
                                                   const SharedPtr<ui::Element>& body) noexcept;
    Result<void> BuildLodCombo() noexcept;
    Result<void> BuildAddMaskButton() noexcept;
    Result<void> BuildDetails(const SharedPtr<ui::Element>& details) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodMenu() noexcept;

    Allocator& allocator_;
    SharedPtr<ClothingState> state_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    const EditorCommands* commands_ = nullptr;
    Delegate<void()> onSynced_;
    SharedPtr<ClothDataList> dataList_;
    SharedPtr<ClothMaskList> maskList_;
    SharedPtr<ClothDeformerSettings> deformer_;
    SharedPtr<ui::ComboButton> lodCombo_;
    SharedPtr<ui::TextLabel> lodText_;
    SharedPtr<ui::Button> addMask_;
    SharedPtr<ui::ExpandableArea> maskArea_;
    SharedPtr<ui::ExpandableArea> deformerArea_;
    SharedPtr<ui::Switcher> detailsSwitcher_;
    SharedPtr<ui::Splitter> splitter_;
};

} // namespace rocks::editor
