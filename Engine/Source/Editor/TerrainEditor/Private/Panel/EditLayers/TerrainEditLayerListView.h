#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerListFrame.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <UiCore/Element.h>

namespace rocks {

class TerrainEditLayerCommands;
class TerrainEditLayerRow;
struct TerrainEditLayerEntry;

// Edit Layers의 목록이다(Docs/Design/Terrain 8.11.3절). 지형의 edit layer마다 줄 하나를 위
// layer부터 둔다. 줄은 layer가 같으면 다시 쓴다. 값만 바뀐 때 줄을 새로 만들면 고치던 이름과 끌던
// 알파가 사라진다.
//
// 사용 예:
//   auto list = SharedPtr<TerrainEditLayerListView>::TryMake(allocator, allocator, commands);
//   if (list && list.Value()->Initialize()) {
//       list.Value()->Sync();   // 목록을 다시 읽을 때마다
//   }
//
// UI 스레드 전용이다.
class TerrainEditLayerListView final : public TerrainLayerListFrame {
    ROCKS_UI_ELEMENT(TerrainEditLayerListView, TerrainLayerListFrame)

public:
    TerrainEditLayerListView(Allocator& allocator,
                             SharedPtr<TerrainEditLayerCommands> commands) noexcept;
    ~TerrainEditLayerListView() noexcept override;

    // 줄을 지금 목록에 맞춘다. 줄을 만들지 못하면 Error 로그를 남기고, 만든 줄까지만 보인다.
    void Sync() noexcept;

    // 보이는 차례의 줄이다. 다음 Sync까지 유효하다.
    Span<const SharedPtr<TerrainEditLayerRow>> Rows() const noexcept {
        return rows_.View();
    }
    // 없으면 null이다.
    SharedPtr<TerrainEditLayerRow> FindRow(const Guid& layer) const noexcept;
    const SharedPtr<TerrainEditLayerCommands>& Commands() const noexcept {
        return commands_;
    }

    // 마지막으로 메뉴를 연 줄의 layer다.
    const Guid& MenuLayer() const noexcept {
        return menuLayer_;
    }
    // event의 자리에 layer의 메뉴를 연다.
    void OpenMenu(const Guid& layer, const ui::PointerEvent& event) noexcept;

private:
    Result<void> CollectRows(Array<SharedPtr<TerrainEditLayerRow>>& out) noexcept;
    Result<SharedPtr<TerrainEditLayerRow>> MakeRow(const TerrainEditLayerEntry& entry) noexcept;

    Result<SharedPtr<ui::Element>> MakeMenu() noexcept override;
    bool WaitsForRename() const noexcept override;
    void StartRename() noexcept override;
    void ForgetRename() noexcept override;

    Allocator& allocator_;
    SharedPtr<TerrainEditLayerCommands> commands_;
    Array<SharedPtr<TerrainEditLayerRow>> rows_{TerrainAllocator()};
    Guid menuLayer_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
