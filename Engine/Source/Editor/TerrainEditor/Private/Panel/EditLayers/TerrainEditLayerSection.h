#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

class TerrainEditLayerCommands;
class TerrainEditLayerListView;
class TerrainEditMode;

namespace ui {

class Button;
class Element;
class NoticeBox;
class TextLabel;

} // namespace ui

// 지형 패널의 Edit Layers 묶음이다(Docs/Design/Terrain 8.11.3절): layer의 수와 더하기 단추, 목록,
// 안내. edit layer의 목록(TerrainEditMode::EditLayerList)을 지금 지형에 맞게 다시 읽는 것도 맡는다.
//
// 사용 예(TerrainPanelLayout):
//   section->Attach(mode);
//   if (mode.ShowsEditLayers()) {
//       (void)section->AddRows(layout, "Edit Layers");
//   }
//   ...
//   section->Refresh();   // 모드나 지형이 바뀐 뒤
//   section->Detach();    // 모드가 끝나기 전
//
// 수명: 줄은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class TerrainEditLayerSection final : public EnableSharedFromThis<TerrainEditLayerSection> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainEditLayerSection(Allocator& allocator) noexcept;
    ~TerrainEditLayerSection();

    TerrainEditLayerSection(const TerrainEditLayerSection&) = delete;
    TerrainEditLayerSection& operator=(const TerrainEditLayerSection&) = delete;

    // mode는 Detach까지 켜져 있다. 오류: 할당 실패.
    Result<void> Attach(TerrainEditMode& mode) noexcept;
    void Detach() noexcept;

    // 헤더 줄과 목록 줄이다. 목록을 지금 지형에서 다시 읽는다.
    Result<void> AddRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // 살아 있는 칸을 지금 지형에 맞춘다. 화면에 없으면 끌던 알파만 끝낸다.
    void Refresh() noexcept;

    // 줄이 부르는 명령이다. Attach한 뒤에 있다.
    const SharedPtr<TerrainEditLayerCommands>& Commands() const noexcept {
        return commands_;
    }

    // 화면에 있는 목록이다. 없으면 null이다(시험).
    SharedPtr<TerrainEditLayerListView> ListView() const noexcept {
        return list_.Lock();
    }

private:
    editor::InspectorRowFactory
        MakeFactory(ElementResult (TerrainEditLayerSection::*make)(Allocator&) noexcept) noexcept;

    // layer의 수와 더하기 단추다.
    ElementResult MakeHeader(Allocator& allocator) noexcept;
    // 목록과 안내를 담은 줄이다.
    ElementResult MakeList(Allocator& allocator) noexcept;
    ElementResult MakeNotice(Allocator& allocator, WeakPtr<ui::NoticeBox>& box) noexcept;

    // 목록을 지금 지형에서 다시 읽는다.
    void ReadLayers() noexcept;
    void SyncHeader() noexcept;
    void SyncNotices() noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    SharedPtr<TerrainEditLayerCommands> commands_;
    // 화면에 있는 칸이다.
    WeakPtr<ui::TextLabel> count_;
    WeakPtr<ui::Button> add_;
    WeakPtr<TerrainEditLayerListView> list_;
    WeakPtr<ui::NoticeBox> blockNotice_;
    WeakPtr<ui::NoticeBox> refusalNotice_;
    // 더하기 단추의 지금 툴팁이다.
    Text addTip_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
