#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>

namespace rocks {

class TerrainEditMode;
struct TerrainScriptBrushEntry;

namespace ui {

class Element;

} // namespace ui

// 지형 패널의 스크립트 brush 묶음이 부르는 명령이다(Docs/Design/Terrain 18.10.2절). 지형을 바꾸는
// 일은 TerrainScriptBrushEditing이 한다. 줄과 메뉴가 함께 쥔다.
//
// 사용 예:
//   auto commands = SharedPtr<TerrainScriptBrushCommands>::TryMake(allocator, allocator);
//   commands.Value()->Attach(mode);
//   commands.Value()->ToggleVisible(brush);
//   ...
//   commands.Value()->Detach();             // 모드가 끝나기 전
//
// 수명: 줄이 이 객체를 쥐므로 모드보다 오래 남을 수 있다. Detach 뒤에는 아무 일도 하지 않는다. UI
// 스레드 전용이다.
class TerrainScriptBrushCommands final {
public:
    explicit TerrainScriptBrushCommands(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    TerrainScriptBrushCommands(const TerrainScriptBrushCommands&) = delete;
    TerrainScriptBrushCommands& operator=(const TerrainScriptBrushCommands&) = delete;

    // mode는 Detach까지 켜져 있다.
    void Attach(TerrainEditMode& mode) noexcept {
        mode_ = &mode;
    }
    void Detach() noexcept {
        mode_ = nullptr;
    }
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

    // 목록의 brush다. 없으면 null이다. 목록이 다시 읽힐 때까지 유효하다.
    const TerrainScriptBrushEntry* Find(ObjectHandle brush) const noexcept;
    // cell의 툴팁을 바꾼다. shown은 지금 툴팁의 글이다: 같으면 그대로 두어 보이던 툴팁이 닫히지
    // 않는다.
    Result<void> SyncToolTip(ui::Element& cell, Text& shown, Text&& toolTip) noexcept;

    bool IsSelected(ObjectHandle brush) const noexcept;
    // Script Brush 도구가 되고 레벨에서 brush만 선택한다.
    void Select(ObjectHandle brush) noexcept;
    void ToggleVisible(ObjectHandle brush) noexcept;
    void ToggleAffects(ObjectHandle brush, TerrainBrushTarget target) noexcept;
    void ShowOnly(ObjectHandle brush) noexcept;
    void Update(ObjectHandle brush) noexcept;
    // 목록의 edit layer가 잠겨 brush를 옮기거나 뗄 수 없는지다.
    bool IsLocked() const noexcept;
    void Duplicate(ObjectHandle brush) noexcept;
    void Remove(ObjectHandle brush) noexcept;

    // --- 차례

    // 끌어서 옮길 수 있는지다: 레벨을 고칠 수 있고 layer가 잠기지 않았다.
    bool CanMove() const noexcept;
    // MoveTo가 brush를 target의 아래에 놓는지다. 거짓이면 위다.
    bool GoesBelow(ObjectHandle brush, ObjectHandle target) const noexcept;
    // brush를 target의 자리로 옮긴다. target은 원래 자리 쪽으로 밀린다.
    void MoveTo(ObjectHandle brush, ObjectHandle target) noexcept;

private:
    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    editor::InspectorRowUi ui_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
