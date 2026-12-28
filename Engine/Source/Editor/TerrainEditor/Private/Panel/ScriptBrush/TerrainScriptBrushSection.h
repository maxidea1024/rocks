#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks {

class TerrainEditMode;
class TerrainScriptBrushCommands;
class TerrainScriptBrushListView;

namespace ui {

class Element;
class NoticeBox;

} // namespace ui

// 지형 패널에서 고른 edit layer의 스크립트 brush를 보이는 묶음이다(Docs/Design/Terrain 18.10.2절):
// 목록과 안내. 목록(TerrainEditMode::ScriptBrushList)을 지금 지형에 맞게 다시 읽는 것도 맡는다.
//
// 사용 예(TerrainPanelLayout):
//   section->Attach(mode);
//   if (mode.ShowsEditLayers()) {
//       (void)section->AddRows(layout, PanelScriptBrushCategory);
//   }
//   ...
//   section->Refresh();   // 모드나 지형이 바뀐 뒤
//   section->Detach();    // 모드가 끝나기 전
//
// 수명: 줄은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class TerrainScriptBrushSection final : public EnableSharedFromThis<TerrainScriptBrushSection> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainScriptBrushSection(Allocator& allocator) noexcept;
    ~TerrainScriptBrushSection();

    TerrainScriptBrushSection(const TerrainScriptBrushSection&) = delete;
    TerrainScriptBrushSection& operator=(const TerrainScriptBrushSection&) = delete;

    // mode는 Detach까지 켜져 있다. 오류: 할당 실패.
    Result<void> Attach(TerrainEditMode& mode) noexcept;
    void Detach() noexcept;

    // 목록과 안내의 줄이다. 목록을 지금 지형에서 다시 읽는다.
    Result<void> AddRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // 살아 있는 칸을 지금 지형에 맞춘다. 화면에 없으면 아무 일도 없다.
    void Refresh() noexcept;

    // 화면에 있는 목록이다. 없으면 null이다(시험).
    SharedPtr<TerrainScriptBrushListView> ListView() const noexcept {
        return list_.Lock();
    }
    // 화면에 있는 안내다: 0은 목록의 안내, 1은 하지 못한 명령의 까닭이다. 없으면 null이다(시험).
    SharedPtr<ui::NoticeBox> Notice(usize index) const noexcept {
        return notices_[index].Lock();
    }

private:
    ElementResult MakeList(Allocator& allocator) noexcept;
    void ReadBrushes() noexcept;
    void SyncNotices() noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    SharedPtr<TerrainScriptBrushCommands> commands_;
    // 화면에 있는 칸이다.
    WeakPtr<TerrainScriptBrushListView> list_;
    WeakPtr<ui::NoticeBox> notices_[2];
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
