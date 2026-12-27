#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Tools/TerrainToolKind.h"
#include "TerrainLayerTarget.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Terrain/Layers/TerrainTargetLayerOrder.h>
#include <Terrain/TerrainAllocator.h>
#include <UiFramework/Controls/NoticeKind.h>

namespace rocks {

class TerrainEditMode;
class TerrainLayerCommands;
class TerrainLayerListView;

namespace ui {

class Button;
class ComboButton;
class EditableTextBox;
class Element;
class Frame;
class HorizontalStack;
class MenuBuilder;
class NoticeBox;
class SearchBox;
class TextLabel;

} // namespace ui

// 지형 패널의 Target Layers 묶음에서 설정 필드가 아닌 줄이다(Docs/Design/Terrain 8.10.5절): layer
// info의 폴더, "Layers" 헤더와 단추, 차례와 거르기, 목록, 안내. 칠 layer의 목록
// (TerrainLayerList)을 지금 지형에 맞게 다시 읽는 것도 맡는다.
//
// 사용 예(TerrainPanelLayout):
//   section->Attach(mode);
//   if (const auto target = TerrainLayerSection::TargetOf(tool)) {
//       (void)section->AddFolderRow(layout, "Target Layers", *target);
//       (void)section->AddListRows(layout, "Target Layers", *target);
//   }
//   ...
//   section->Refresh();   // 모드나 지형이 바뀐 뒤
//   section->Detach();    // 모드가 끝나기 전
//
// 수명: 줄은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class TerrainLayerSection final : public EnableSharedFromThis<TerrainLayerSection> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainLayerSection(Allocator& allocator) noexcept;
    ~TerrainLayerSection();

    TerrainLayerSection(const TerrainLayerSection&) = delete;
    TerrainLayerSection& operator=(const TerrainLayerSection&) = delete;

    // mode는 Detach까지 켜져 있다. 오류: 할당 실패.
    Result<void> Attach(TerrainEditMode& mode) noexcept;
    void Detach() noexcept;

    // 도구가 고치는 대상이다. 묶음을 보이지 않는 도구(Manage 탭과 영역 칠하기)면 비어 있다.
    static Optional<TerrainLayerTarget> TargetOf(TerrainToolKind tool) noexcept;

    // 새 layer info의 폴더 줄이다. 칠 layer를 고치는 도구에만 부른다.
    Result<void> AddFolderRow(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // 헤더 줄과 목록 줄이다. 목록을 지금 지형에서 다시 읽는다.
    Result<void> AddListRows(editor::InspectorLayoutBuilder& layout, StringView category,
                             TerrainLayerTarget target) noexcept;
    // 살아 있는 칸을 지금 지형에 맞춘다.
    void Refresh() noexcept;

    // 줄이 부르는 명령이다. Attach한 뒤에 있다.
    const SharedPtr<TerrainLayerCommands>& Commands() const noexcept {
        return commands_;
    }

    // 화면에 있는 목록이다. 없으면 null이다(시험).
    SharedPtr<TerrainLayerListView> ListView() const noexcept {
        return list_.Lock();
    }

private:
    // 아이콘 하나와 메뉴가 있는 단추다.
    using MenuMaker = ElementResult (TerrainLayerSection::*)(ui::ComboButton&) noexcept;

    editor::InspectorRowFactory
        MakeFactory(ElementResult (TerrainLayerSection::*make)(Allocator&) noexcept) noexcept;

    ElementResult MakeFolderCell(Allocator& allocator) noexcept;
    ElementResult MakeHeader(Allocator& allocator) noexcept;
    Result<void> AddHeaderButtons(Allocator& allocator, ui::HorizontalStack& line) noexcept;
    // 차례와 거르기, 목록, 안내를 담은 줄이다.
    ElementResult MakeList(Allocator& allocator) noexcept;
    ElementResult MakeOptions(Allocator& allocator) noexcept;
    // icon은 단추의 그림을 받는다. 지금 고른 것을 보인다.
    ElementResult MakeOptionCombo(Allocator& allocator, const Text& toolTip, MenuMaker makeMenu,
                                  WeakPtr<ui::Frame>& icon) noexcept;
    ElementResult MakeFilterBox(Allocator& allocator) noexcept;
    ElementResult MakeNotice(Allocator& allocator, ui::NoticeKind kind, Text&& message,
                             WeakPtr<ui::NoticeBox>& box) noexcept;

    ElementResult MakeSortMenu(ui::ComboButton& combo) noexcept;
    ElementResult MakeUnusedMenu(ui::ComboButton& combo) noexcept;
    // 메뉴를 만들고 fill이 항목을 넣는다.
    ElementResult MakeMenu(ui::ComboButton& combo,
                           void (TerrainLayerSection::*fill)(ui::MenuBuilder&) noexcept) noexcept;
    void FillSortMenu(ui::MenuBuilder& menu) noexcept;
    void FillUnusedMenu(ui::MenuBuilder& menu) noexcept;

    // 목록을 지금 지형에서 다시 읽는다.
    void ReadLayers() noexcept;
    void SyncFolder() noexcept;
    void SyncHeader() noexcept;
    void SyncOptions() noexcept;
    void SyncNotices() noexcept;
    bool HasLayers() const noexcept;
    bool ShowsUnused() const noexcept;

    void ChooseOrder(TerrainTargetLayerOrder order) noexcept;
    void ChooseDirection(bool isDescending) noexcept;
    void ChooseUnused(bool shows) noexcept;
    void ChooseFilter(StringView text) noexcept;
    void PressFolder(const ui::Element& from) noexcept;
    void PressMaterials() noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    SharedPtr<TerrainLayerCommands> commands_;
    TerrainLayerTarget target_ = TerrainLayerTarget::Weight;
    // 화면에 있는 칸이다.
    WeakPtr<ui::EditableTextBox> folder_;
    WeakPtr<ui::TextLabel> header_;
    WeakPtr<ui::Frame> sortIcon_;
    WeakPtr<ui::Frame> unusedIcon_;
    WeakPtr<ui::SearchBox> filter_;
    WeakPtr<TerrainLayerListView> list_;
    WeakPtr<ui::NoticeBox> emptyNotice_;
    WeakPtr<ui::NoticeBox> missingNotice_;
    WeakPtr<ui::NoticeBox> filteredNotice_;
    WeakPtr<ui::NoticeBox> refusalNotice_;
    // 폴더 칸에 마지막으로 넣은 경로다.
    String shownFolder_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
