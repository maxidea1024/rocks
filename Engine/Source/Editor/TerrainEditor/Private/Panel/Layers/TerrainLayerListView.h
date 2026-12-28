#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerListFrame.h"
#include "TerrainLayerTarget.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Terrain/TerrainAllocator.h>
#include <UiCore/Element.h>

namespace rocks {

class TerrainLayerCommands;
class TerrainLayerRow;

// Target Layers의 목록이다(Docs/Design/Terrain 8.10.5절). TerrainLayerList가 보이라고 한 layer마다
// 줄 하나를 그 차례로 두거나, 높이나 구멍의 줄 하나를 둔다.
//
// - 줄은 이름이 같으면 다시 쓴다. 값만 바뀐 때 줄을 새로 만들면 고치던 이름과 끌던 줄이 사라진다.
// - 줄의 메뉴와, TerrainLayerCommands가 예약한 이름 고치기의 시작도 맡는다.
//
// 사용 예:
//   auto list = SharedPtr<TerrainLayerListView>::TryMake(allocator, allocator, commands,
//                                                        TerrainLayerTarget::Weight);
//   if (list && list.Value()->Initialize()) {
//       list.Value()->Sync();   // 목록을 다시 읽을 때마다
//   }
//
// UI 스레드 전용이다.
class TerrainLayerListView final : public TerrainLayerListFrame {
    ROCKS_UI_ELEMENT(TerrainLayerListView, TerrainLayerListFrame)

public:
    TerrainLayerListView(Allocator& allocator, SharedPtr<TerrainLayerCommands> commands,
                         TerrainLayerTarget target) noexcept;
    ~TerrainLayerListView() noexcept override;

    // 줄을 지금 목록에 맞춘다. 줄을 만들지 못하면 Error 로그를 남기고, 만든 줄까지만 보인다.
    void Sync() noexcept;

    TerrainLayerTarget Target() const noexcept {
        return target_;
    }
    // 보이는 차례의 줄이다. 다음 Sync까지 유효하다.
    Span<const SharedPtr<TerrainLayerRow>> Rows() const noexcept {
        return rows_.View();
    }
    // 없으면 null이다.
    SharedPtr<TerrainLayerRow> FindRow(Name layer) const noexcept;
    const SharedPtr<TerrainLayerCommands>& Commands() const noexcept {
        return commands_;
    }
    // 마지막으로 메뉴를 연 줄이다.
    TerrainLayerTarget MenuTarget() const noexcept {
        return menuTarget_;
    }
    Name MenuLayer() const noexcept {
        return menuLayer_;
    }

    // event의 자리에 줄의 메뉴를 연다. 칠 layer의 줄이면 그 layer다.
    void OpenMenu(TerrainLayerTarget target, Name layer, const ui::PointerEvent& event) noexcept;

private:
    // 목록에 맞는 줄을 out에 담는다. 있던 줄을 다시 쓴다.
    Result<void> CollectRows(Array<SharedPtr<TerrainLayerRow>>& out) noexcept;
    Result<SharedPtr<TerrainLayerRow>> MakeRow(Name layer) noexcept;

    Result<SharedPtr<ui::Element>> MakeMenu() noexcept override;
    bool WaitsForRename() const noexcept override;
    void StartRename() noexcept override;
    void ForgetRename() noexcept override;

    Allocator& allocator_;
    SharedPtr<TerrainLayerCommands> commands_;
    TerrainLayerTarget target_;
    Array<SharedPtr<TerrainLayerRow>> rows_{TerrainAllocator()};
    // 메뉴를 연 줄이다.
    TerrainLayerTarget menuTarget_ = TerrainLayerTarget::Weight;
    Name menuLayer_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
