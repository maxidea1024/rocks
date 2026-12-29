#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <UiCore/ChildWindowService.h>
#include <UiFramework/Application/Application.h>

namespace rocks::curve_cell_test {

// 창 없이 자식 창 하나를 대신하는 서비스다. 내용은 따로 둔 Application에서 배치하고 입력을 받는다.
// 진짜 창처럼 CloseChild는 다음 Step에서 내용을 놓고, 사용자가 닫으면 편집을 먼저 확정한다.
class FakeChildWindows final : public ui::ChildWindowService {
public:
    explicit FakeChildWindows(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<ui::ChildWindowId> OpenChild(ui::ChildWindowRequest&& asked,
                                        const SharedPtr<ui::Element>& shown) noexcept override {
        Drop();
        request = Move(asked);
        content = shown;
        app.SetRoot(shown);
        id = ++opened;
        return Result<ui::ChildWindowId>::Success(id);
    }

    Result<void> CloseChild(ui::ChildWindowId closing) noexcept override {
        if (id == 0 || closing != id) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        id = 0;
        dropPending_ = true;
        return Result<void>::Success();
    }

    Result<void> RevealChild(ui::ChildWindowId revealing) noexcept override {
        if (id == 0 || revealing != id) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++revealed;
        return Result<void>::Success();
    }

    // 사용자가 닫기 단추를 눌렀다.
    void CloseByUser() noexcept {
        app.DismissPopups();
        (void)app.SetFocus(0, {});
        id = 0;
        Drop();
        Delegate<void()> closed = Move(request.onClosed);
        if (closed.IsBound()) {
            closed.Execute();
        }
    }

    bool IsOpen() const noexcept {
        return id != 0;
    }

    bool Step() noexcept {
        if (dropPending_) {
            Drop();
        }

        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(request.size, {}), 1.0f).IsOk();
    }

    ui::Application app;
    SharedPtr<ui::Element> content;
    ui::ChildWindowRequest request{};
    ui::ChildWindowId id = 0;
    uint64 opened = 0;
    uint32 revealed = 0;

private:
    void Drop() noexcept {
        dropPending_ = false;
        app.SetRoot({});
        content.Reset();
    }

    bool dropPending_ = false;
};

} // namespace rocks::curve_cell_test
