#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerAction.h"
#include "../../EditLayers/TerrainEditLayerCheck.h"

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class TerrainEditMode;
struct TerrainEditLayerEntry;

namespace ui {

class Element;

} // namespace ui

// 지형 패널의 Edit Layers 묶음이 부르는 명령이다(Docs/Design/Terrain 8.11.3절). 지형을 바꾸는 일은
// TerrainEditLayerEditing이 하고, 여기서는 묻는 창과 종류를 고르는 창, 이름 고치기의 예약, 알파
// 끌기와 칸의 연결, Inspector에 보이기를 다룬다. 줄과 메뉴가 함께 쥔다.
//
// 사용 예:
//   auto commands = SharedPtr<TerrainEditLayerCommands>::TryMake(allocator, allocator);
//   commands.Value()->Attach(mode);
//   commands.Value()->AskDelete(layer, *button);
//   ...
//   commands.Value()->Detach();             // 모드가 끝나기 전
//
// 수명: 줄이 이 객체를 쥐므로 모드보다 오래 남을 수 있다. Detach 뒤에는 아무 일도 하지 않는다. UI
// 스레드 전용이다.
class TerrainEditLayerCommands final : public EnableSharedFromThis<TerrainEditLayerCommands> {
public:
    explicit TerrainEditLayerCommands(Allocator& allocator) noexcept
        : allocator_(allocator), icons_(allocator) {
    }

    TerrainEditLayerCommands(const TerrainEditLayerCommands&) = delete;
    TerrainEditLayerCommands& operator=(const TerrainEditLayerCommands&) = delete;

    // mode는 Detach까지 켜져 있다.
    void Attach(TerrainEditMode& mode) noexcept {
        mode_ = &mode;
    }
    // 끌던 알파를 확정하고 모드를 놓는다.
    void Detach() noexcept;
    // 없으면 null이다.
    TerrainEditMode* Mode() const noexcept {
        return mode_;
    }

    // 줄이 쓰는 글자 재료다. 배치가 줄을 짓기 전에 준다.
    void SetRowUi(const editor::InspectorRowUi& ui) noexcept {
        ui_ = ui;
    }
    const editor::InspectorRowUi& RowUi() const noexcept {
        return ui_;
    }

    // 목록의 layer다. 없으면 null이다. 목록이 다시 읽힐 때까지 유효하다.
    const TerrainEditLayerEntry* Find(const Guid& layer) const noexcept;
    // action을 지금 할 수 있는지다. 모드가 없으면 할 수 없고 글이 비어 있다.
    TerrainEditLayerCheck Check(TerrainEditLayerAction action, const Guid& layer) const noexcept;
    // 할 수 있으면 cell을 켜고, 툴팁을 그 글이나 까닭으로 한다. shown은 지금 툴팁의 글이다: 같으면
    // 그대로 두어 보이던 툴팁이 닫히지 않는다.
    Result<void> SyncAction(ui::Element& cell, Text& shown, TerrainEditLayerAction action,
                            const Guid& layer) noexcept;
    // cell의 툴팁만 SyncAction처럼 맞춘다.
    Result<void> SyncToolTip(ui::Element& cell, Text& shown, Text&& toolTip) noexcept;
    // 종류의 그림과 설명이다. 읽지 못하면 기본 그림과 빈 글이다.
    ui::VectorImageKey KindIcon(TypeId kind) noexcept;
    Text KindHelp(TypeId kind) const noexcept;

    bool IsSelected(const Guid& layer) const noexcept;
    void Select(const Guid& layer) noexcept;
    // Splines 도구와 마지막에 쓴 도구 사이를 오간다(TerrainEditMode::ToggleSplinesTool).
    void ToggleSplinesTool(const Guid& layer) noexcept;
    void ToggleVisible(const Guid& layer) noexcept;
    void ToggleLocked(const Guid& layer) noexcept;
    void ShowOnly(const Guid& layer) noexcept;
    void ShowAll() noexcept;
    // layer의 속성을 Inspector에 보인다.
    void Inspect(const Guid& layer) noexcept;

    // --- 묻고 하는 명령. from이 붙은 창 위에 묻는다.

    // 종류를 고르게 하고 그 layer를 만든다. 만들 수 없으면 까닭을 창으로 보인다. 그때 from이
    // 사라졌으면 까닭은 목록 아래에 남는다.
    void AskCreate(const WeakPtr<ui::Element>& from) noexcept;
    void AskDelete(const Guid& layer, const ui::Element& from) noexcept;
    void AskCollapse(const Guid& layer, const ui::Element& from) noexcept;
    void AskCollapseAll(const ui::Element& from) noexcept;
    void AskClear(const Guid& layer, const ui::Element& from) noexcept;

    // --- 차례

    // 끌어서 옮길 수 있는지다: 도구가 edit layer를 고치고 layer가 잠기지 않았다.
    bool CanMove(const Guid& layer) const noexcept;
    // MoveTo가 layer를 target의 아래에 놓는지다. 거짓이면 위다.
    bool GoesBelow(const Guid& layer, const Guid& target) const noexcept;
    void MoveTo(const Guid& layer, const Guid& target) noexcept;

    // --- 스크립트 brush(18.10.2절)

    // 지형 terrainGuid의 edit layer from에 있는 brush를 layer로 옮길 수 있는지다: 이 지형이고, 다른
    // layer고, 그 종류가 brush를 받고, 잠기지 않았다.
    bool CanTakeBrush(const Guid& terrainGuid, const Guid& from, const Guid& layer) const noexcept;
    // 다른 layer의 brush를 layer의 끝으로 옮기고 그 layer를 고른다.
    void TakeBrush(ObjectHandle brush, const Guid& layer) noexcept;
    // 붙지 않은 brush를 layer의 끝에 붙이고 그 layer를 고른다.
    void AssignBrush(ObjectHandle brush, const Guid& layer) noexcept;

    // --- 이름

    void RequestRename(const Guid& layer) noexcept {
        renaming_ = layer;
    }
    // 이름 고치기를 기다리는 layer다. 없으면 null이다.
    const Guid& PendingRename() const noexcept {
        return renaming_;
    }
    void ForgetRename() noexcept {
        renaming_ = {};
    }
    // text를 layer의 이름으로 쓸 수 없으면 거짓이고 problem이 까닭이다.
    bool CheckName(const Guid& layer, StringView text, Text& problem) const noexcept;
    void Rename(const Guid& layer, StringView text) noexcept;

    // --- 알파. 끌기 하나가 undo 하나다.

    // cell은 끄는 칸이다. 끌기를 할 수 없으면 까닭이 남고 EndAlpha까지의 값은 버려진다.
    void BeginAlpha(const Guid& layer, const WeakPtr<ui::Element>& cell) noexcept;
    // 끄는 중의 값이다. 끌지 않으면 아무 일도 없다.
    void DragAlpha(double alpha) noexcept;
    // 확정한 값이다. 끄는 중이면 마지막 끈 값이 된다.
    void CommitAlpha(const Guid& layer, double alpha) noexcept;
    void EndAlpha() noexcept;
    // 끌던 칸이 사라졌으면 끌기를 끝낸다. 놓는 알림은 오지 않는다.
    void EndLostAlpha() noexcept;

private:
    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    editor::InspectorRowUi ui_;
    editor::ClassIconCache icons_;
    Guid renaming_{};
    WeakPtr<ui::Element> alphaCell_;
    bool isDraggingAlpha_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
