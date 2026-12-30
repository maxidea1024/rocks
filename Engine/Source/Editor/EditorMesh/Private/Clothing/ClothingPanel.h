#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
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

class ClothAddMenu;
class ClothDataList;
class ClothDeformerSettings;
class ClothMaskList;
class ClothingState;
class ClothPaintMode;
class ClothPaintPanel;
class EditorAssetSession;
class EditorCommands;
class ShellAssetBrowsing;

// Clothing 탭의 내용이다(Docs/Design/MeshEditor 12.5절 — UE SClothPaintTab·SClothAssetSelector):
// 위에는 펼침 영역 셋(천 목록과 천 더하기 단추·LOD 콤보, 마스크 목록과 더하기 단추, Mesh Proxy
// Deformer), 아래에는 고른 천의 Details다. 천을 고르지 않았으면 뒤의 두 영역이 접혀 없어지고
// Details 자리에는 안내 글이 있다. 칠하기가 켜진 동안에는 맨 아래에 칠하기 설정(ClothPaintPanel)이
// 더 있다. 소유 스레드 전용이다.
class ClothingPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(ClothingPanel, ui::Element)

public:
    // details는 고른 천의 Details 요소다. onSynced는 상태를 화면에 맞춘 뒤 부른다(Details 배치가
    // 듣는다). commands는 이 요소보다 오래 산다(없어도 된다).
    // paint는 이 창의 칠하기 상태이고 이 요소의 Disconnect까지 산다. makePaint는 칠하기 설정을
    // 만들고, 처음 켤 때 한 번 부른다(실패하면 다음에 켤 때 다시). 둘 다 없으면 그 칸이 없다.
    struct Args {
        SharedPtr<ClothingState> state{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::Element> details{};
        Delegate<void()> onSynced{};
        ClothPaintMode* paint = nullptr;
        Delegate<Result<SharedPtr<ClothPaintPanel>>()> makePaint{};
        // 다른 메시의 천을 고르는 곳이다. Disconnect까지 산다. 없으면 Add Clothing이 꺼진다.
        EditorAssetSession* assets = nullptr;
        ShellAssetBrowsing* browsing = nullptr;
    };

    explicit ClothingPanel(Allocator& allocator) noexcept;
    ~ClothingPanel() noexcept override;

    // 화면을 짓고 상태를 듣기 시작한다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument,
    // 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 듣지 않는다. onSynced와 칠하기 설정의 편집 창구도 놓는다(창 내용을 놓을 때).
    void Disconnect() noexcept;

    ClothDataList* DataList() const noexcept;
    ClothMaskList* MaskList() const noexcept;
    ClothDeformerSettings* Deformer() const noexcept;
    ClothAddMenu* AddMenu() const noexcept;
    ui::ComboButton* LodCombo() const noexcept;
    ui::Button* AddMaskButton() const noexcept;
    ui::ExpandableArea* MaskArea() const noexcept;
    ui::ExpandableArea* DeformerArea() const noexcept;
    // 칠하기 설정이다(칠하기를 켠 적이 없으면 null).
    ClothPaintPanel* PaintPanel() const noexcept;
    // 천을 골랐으면 Details, 아니면 안내 글을 보이는 전환기다.
    ui::Switcher* DetailsSwitcher() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void Sync() noexcept;
    // 칠하기 설정 칸을 칠하기 상태에 맞춘다.
    void SyncPaint() noexcept;
    Result<void> BuildAreas(ui::StackPanel& areas) noexcept;
    Result<SharedPtr<ui::ExpandableArea>> MakeArea(const Text& title,
                                                   const SharedPtr<ui::Element>& control,
                                                   const SharedPtr<ui::Element>& body) noexcept;
    // Clothing Data 머리의 단추 줄(천 더하기와 LOD 콤보)이다.
    Result<SharedPtr<ui::Element>> BuildDataControls() noexcept;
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
    ClothPaintMode* paint_ = nullptr;
    Delegate<Result<SharedPtr<ClothPaintPanel>>()> makePaint_;
    SharedPtr<ClothPaintPanel> paintPanel_;
    // 칠하기 설정을 만들지 못했다(다음에 켤 때 다시 한다).
    bool paintFailed_ = false;
    UniquePtr<ClothAddMenu> addMenu_;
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
