#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Import/TerrainFileLayer.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainEditMode;
class TerrainLayerCommands;
class TerrainLayerThumbnail;

namespace ui {

class Button;
class CheckBox;
class EditableTextBox;
class Element;

} // namespace ui

// Import/Export 도구에서 칠 layer마다의 줄이다(Docs/Design/Terrain 8.10.6절 TN8e2 — UE
// FLandscapeEditorCustomNodeBuilder_ImportExportLayers): 체크 상자, 그림, 이름 / 파일 칸. 값은 도구
// 설정에 있고 편집 모드의 함수로 바꾼다.
//
// 사용 예(TerrainPanelLayout):
//   rows->Attach(mode, commands);
//   (void)rows->AddRows(layout, "Import Export");
//   ...
//   if (rows->IsStale()) { ... 다시 짓기를 부탁한다 ... } else { rows->Refresh(); }
//   rows->Detach();    // 모드가 끝나기 전
//
// 수명: 줄은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class TerrainLayerFileRows final : public EnableSharedFromThis<TerrainLayerFileRows> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainLayerFileRows(Allocator& allocator) noexcept;
    ~TerrainLayerFileRows();

    TerrainLayerFileRows(const TerrainLayerFileRows&) = delete;
    TerrainLayerFileRows& operator=(const TerrainLayerFileRows&) = delete;

    // mode는 Detach까지 켜져 있다. commands는 그림이 쓴다.
    void Attach(TerrainEditMode& mode, const SharedPtr<TerrainLayerCommands>& commands) noexcept;
    void Detach() noexcept;

    // "..." 단추가 부를 함수다. 인자는 칠 layer의 이름이다. 고른 파일은 Choose로 준다.
    void SetOnBrowse(Delegate<void(StringView)>&& browse) noexcept {
        browse_ = Move(browse);
    }
    // 마지막으로 "..."을 누른 칠 layer의 파일로 path를 정한다. 모드를 놓았으면 아무 일도 없다.
    void Choose(StringView path) noexcept;

    // "Layers" 헤더와 칠 layer마다의 줄을 더한다. 오류: 할당 실패, 작성기의 오류.
    Result<void> AddRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // 지형의 칠 layer가 지은 줄과 다른지다.
    bool IsStale() const noexcept;
    // 살아 있는 칸을 지금 설정에 맞춘다.
    void Refresh() noexcept;

private:
    // 줄 하나와 화면에 있는 칸이다.
    struct Row {
        TerrainFileLayer layer;
        // 파일 칸에 마지막으로 넣은 경로다.
        String shown{TerrainAllocator()};
        WeakPtr<ui::CheckBox> check;
        WeakPtr<TerrainLayerThumbnail> thumbnail;
        WeakPtr<ui::EditableTextBox> box;
        WeakPtr<ui::Button> browse;
    };

    using MakeCall = ElementResult (TerrainLayerFileRows::*)(Allocator&, Row&) noexcept;

    Result<void> AddRow(editor::InspectorLayoutBuilder& layout, StringView category, const Row& row,
                        usize index) noexcept;
    // 다시 지으면서 사라진 줄이면 null이다.
    Row* Find(Name layer) noexcept;
    template <MakeCall Make>
    editor::InspectorRowFactory MakeFactory(Name layer) noexcept;
    ElementResult MakeName(Allocator& allocator, Row& row) noexcept;
    ElementResult MakeFile(Allocator& allocator, Row& row) noexcept;

    // 그림이 보이는 칠 layer의 색과 묶음을 다시 읽는다.
    void ReadLayers() noexcept;
    void Sync(Row& row) noexcept;
    void Commit(Name layer, StringView path, bool isForced) noexcept;
    void PressBrowse(Name layer) noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    SharedPtr<TerrainLayerCommands> commands_;
    Delegate<void(StringView)> browse_;
    String browsed_{TerrainAllocator()};
    Array<Row> rows_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
