#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks {

namespace ui {

class MenuAnchor;
class UiTimer;
class VerticalStack;

} // namespace ui

// 지형 패널에 있는 줄 목록의 바탕이다(Docs/Design/Terrain 8.10.5절, 8.11.3절). 줄을 세로로 두고,
// 줄의 메뉴와 이름 고치기의 시작을 맡는다. 줄을 만들고 고르는 일은 파생 클래스가 한다.
//
// - 이름 고치기는 줄이 화면에 배치된 다음 프레임에 시작한다. 방금 만든 줄은 아직 초점을 받지
//   못한다. 파생 클래스는 고칠 줄을 기억하고 WaitsForRename과 StartRename으로 알린다.
//
// 사용 예(파생 클래스의 Sync):
//   Array<SharedPtr<MyRow>> rows(allocator);
//   ... 있던 줄을 다시 쓰거나 새로 만들어 rows에 담는다 ...
//   (void)ShowRows(rows_, Move(rows));
//   if (WaitsForRename()) { ScheduleRename(); }
//
// UI 스레드 전용이다.
class TerrainLayerListFrame : public ui::Overlay {
    ROCKS_UI_ELEMENT(TerrainLayerListFrame, ui::Overlay)

public:
    ~TerrainLayerListFrame() noexcept override;

    // 오류: 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;

    // 줄의 메뉴다. Initialize 뒤에 있다.
    const SharedPtr<ui::MenuAnchor>& Menu() const noexcept {
        return menu_;
    }

    // 이름 고치기를 다음 프레임에 시작한다. 화면에 붙지 않았으면 붙은 뒤의 배치가 한다.
    void ScheduleRename() noexcept;

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    explicit TerrainLayerListFrame(Allocator& allocator) noexcept;

    bool IsInitialized() const noexcept {
        return static_cast<bool>(stack_);
    }

    // shown을 rows로 바꾸고 달라진 자리부터 화면에 다시 붙인다. 오류: 할당 실패. 붙이지 못한 줄은
    // 버리므로 다음에 다시 만든다.
    template <typename Row>
    Result<void> ShowRows(Array<SharedPtr<Row>>& shown, Array<SharedPtr<Row>>&& rows) noexcept {
        usize kept = 0;
        while (kept < shown.Size() && kept < rows.Size() && shown[kept] == rows[kept]) {
            ++kept;
        }

        for (usize index = kept; index < shown.Size(); ++index) {
            DetachRow(*shown[index]);
        }

        auto attached = Result<void>::Success();
        usize count = kept;
        while (attached && count < rows.Size()) {
            attached = AttachRow(rows[count]);
            count += attached ? 1 : 0;
        }

        while (rows.Size() > count) {
            (void)rows.TryPopBack();
        }

        shown = Move(rows);
        return attached;
    }

    // event의 자리에 메뉴를 연다. 내용은 MakeMenu다.
    void OpenMenuAt(const ui::PointerEvent& event) noexcept;

private:
    virtual Result<SharedPtr<ui::Element>> MakeMenu() noexcept = 0;
    // 이름을 고치려고 기다리는 줄이 목록에 있는지다.
    virtual bool WaitsForRename() const noexcept = 0;
    // 기다리던 줄의 이름을 고치기 시작한다. 고칠 수 없으면 잊는다.
    virtual void StartRename() noexcept = 0;
    // 기다리던 줄을 잊는다.
    virtual void ForgetRename() noexcept = 0;

    Result<SharedPtr<ui::Element>> CallMakeMenu() noexcept {
        return MakeMenu();
    }
    Result<void> AttachRow(const SharedPtr<ui::Element>& row) noexcept;
    void DetachRow(ui::Element& row) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::MenuAnchor> menu_;
    SharedPtr<ui::UiTimer> renameTimer_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
