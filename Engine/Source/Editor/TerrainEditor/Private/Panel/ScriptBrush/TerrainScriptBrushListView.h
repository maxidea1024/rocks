#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerListFrame.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainScriptBrushCommands;
class TerrainScriptBrushRow;
struct TerrainScriptBrushEntry;

// 스크립트 brush의 목록이다(Docs/Design/Terrain 18.10.2절). 고른 edit layer의 brush마다 줄 하나를
// 먼저 그리는 것부터 둔다. 줄은 brush가 같으면 다시 쓴다.
//
// 사용 예:
//   auto list = SharedPtr<TerrainScriptBrushListView>::TryMake(allocator, allocator, commands);
//   if (list && list.Value()->Initialize()) {
//       list.Value()->Sync();   // 목록을 다시 읽을 때마다
//   }
//
// UI 스레드 전용이다.
class TerrainScriptBrushListView final : public TerrainLayerListFrame {
    ROCKS_UI_ELEMENT(TerrainScriptBrushListView, TerrainLayerListFrame)

public:
    TerrainScriptBrushListView(Allocator& allocator,
                               SharedPtr<TerrainScriptBrushCommands> commands) noexcept;
    ~TerrainScriptBrushListView() noexcept override;

    // 줄을 지금 목록에 맞춘다. 줄을 만들지 못하면 Error 로그를 남기고, 만든 줄까지만 보인다.
    void Sync() noexcept;

    // 보이는 차례의 줄이다. 다음 Sync까지 유효하다.
    Span<const SharedPtr<TerrainScriptBrushRow>> Rows() const noexcept {
        return rows_.View();
    }
    const SharedPtr<TerrainScriptBrushCommands>& Commands() const noexcept {
        return commands_;
    }

    // 마지막으로 메뉴를 연 줄의 brush다.
    ObjectHandle MenuBrush() const noexcept {
        return menuBrush_;
    }
    // event의 자리에 brush의 메뉴를 연다.
    void OpenMenu(ObjectHandle brush, const ui::PointerEvent& event) noexcept;

private:
    Result<void> CollectRows(Array<SharedPtr<TerrainScriptBrushRow>>& out) noexcept;
    Result<SharedPtr<TerrainScriptBrushRow>>
    FindOrMakeRow(const TerrainScriptBrushEntry& entry) noexcept;

    Result<SharedPtr<ui::Element>> MakeMenu() noexcept override;
    // 이름은 Outliner에서 고친다.
    bool WaitsForRename() const noexcept override {
        return false;
    }
    void StartRename() noexcept override {
    }
    void ForgetRename() noexcept override {
    }

    Allocator& allocator_;
    SharedPtr<TerrainScriptBrushCommands> commands_;
    Array<SharedPtr<TerrainScriptBrushRow>> rows_{TerrainAllocator()};
    ObjectHandle menuBrush_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
