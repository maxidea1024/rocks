#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainNewLayer.h"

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
struct TerrainAutoFillOptions;

namespace ui {

class EditableTextBox;
class Element;
class VerticalStack;

} // namespace ui

// New 도구에서 고른 머티리얼의 칠 layer마다의 줄이다(Docs/Design/Terrain 8.10.6절 TN8e3 — UE
// FLandscapeEditorStructCustomization_FLandscapeImportLayer): 그림과 이름 / layer info 칸과 "+",
// 가져올 때는 파일 칸. 값은 도구 설정에 있고 TerrainNewLayerEditing과 편집 모드의 함수로 바꾼다.
//
// 사용 예(TerrainPanelLayout):
//   rows->Attach(mode, commands);
//   (void)rows->AddRows(layout, "New Terrain");
//   ...
//   if (rows->IsStale()) { ... 다시 짓기를 부탁한다 ... } else { rows->Refresh(); }
//   rows->Detach();    // 모드가 끝나기 전
//
// 수명: 줄은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class TerrainNewLayerRows final : public EnableSharedFromThis<TerrainNewLayerRows> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainNewLayerRows(Allocator& allocator) noexcept;
    ~TerrainNewLayerRows();

    TerrainNewLayerRows(const TerrainNewLayerRows&) = delete;
    TerrainNewLayerRows& operator=(const TerrainNewLayerRows&) = delete;

    // mode는 Detach까지 켜져 있다. commands는 그림과 에셋 창이 쓴다.
    void Attach(TerrainEditMode& mode, const SharedPtr<TerrainLayerCommands>& commands) noexcept;
    void Detach() noexcept;

    // "..." 단추가 부를 함수다. 인자는 칠 layer의 이름이다. 고른 파일은
    // TerrainEditMode::ChooseLayerFile로 준다.
    void SetOnBrowse(Delegate<void(StringView)>&& browse) noexcept {
        browse_ = Move(browse);
    }

    // "Layers" 헤더와 칠 layer마다의 줄을 더한다. 칠 layer가 없으면 안내 줄이다. 오류: 할당 실패,
    // 작성기의 오류.
    Result<void> AddRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // 머티리얼의 칠 layer가 지은 줄과 다른지다.
    bool IsStale() const noexcept;
    // 살아 있는 칸을 지금 설정에 맞춘다. IsStale이 거짓일 때만 부른다.
    void Refresh() noexcept;

private:
    // 줄 하나와 화면에 있는 칸이다.
    struct Row {
        TerrainNewLayer layer;
        // 파일 칸에 마지막으로 넣은 경로다.
        String shown{TerrainAllocator()};
        WeakPtr<TerrainLayerThumbnail> thumbnail;
        WeakPtr<ui::EditableTextBox> box;
    };

    using MakeCall = ElementResult (TerrainNewLayerRows::*)(Allocator&, Row&) noexcept;

    Result<void> AddHeader(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    Result<void> AddHint(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    Result<void> AddRow(editor::InspectorLayoutBuilder& layout, StringView category, const Row& row,
                        usize index) noexcept;
    // 지금 줄이다. 읽지 못하면 Error 로그와 거짓이다.
    bool Collect(Array<TerrainNewLayer>& out) const noexcept;
    // 다시 지으면서 사라진 줄이면 null이다. 모드를 놓았어도 null이다.
    Row* Find(Name layer) noexcept;
    template <MakeCall Make>
    editor::InspectorRowFactory MakeFactory(Name layer) noexcept;
    ElementResult MakeHeader(Allocator& allocator) noexcept;
    ElementResult MakeName(Allocator& allocator, Row& row) noexcept;
    ElementResult MakeValue(Allocator& allocator, Row& row) noexcept;
    Result<void> AddInfoLine(Allocator& allocator, Row& row, ui::VerticalStack& lines) noexcept;
    Result<void> AddFileLine(Allocator& allocator, Row& row, ui::VerticalStack& lines) noexcept;

    void Sync(Row& row) noexcept;
    void Commit(Name layer, StringView path, bool isForced) noexcept;
    void PressBrowse(Name layer) noexcept;
    void AskAutoFill(const ui::Element& from) noexcept;
    void AutoFill(const TerrainAutoFillOptions& options) noexcept;
    // 새 layer info의 경로를 묻고 만든다.
    void AskCreateInfo(Name layer, const ui::Element& from) noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    SharedPtr<TerrainLayerCommands> commands_;
    Delegate<void(StringView)> browse_;
    Array<Row> rows_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
