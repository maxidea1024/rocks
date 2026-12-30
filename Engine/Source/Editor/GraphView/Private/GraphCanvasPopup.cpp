#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

Result<void> GraphCanvas::OpenPopup(Vec2 graphPoint, SharedPtr<ui::Element> content,
                                    Delegate<void()>&& onClosed, uint32 user) noexcept {
    if (!content) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (popupAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CloseActionMenu();
    CloseContextMenu();
    // 앞 팝업의 닫힘 알림이 끝난 뒤에 새 것을 둔다.
    ClosePopup();
    popupContent_ = Move(content);
    return OpenPopupAnchor(graphPoint, Move(onClosed), user, ui::FocusCause::Pointer);
}

Result<void> GraphCanvas::OpenMenu(Vec2 graphPoint, FillMenuHandler&& fill,
                                   Delegate<void()>&& onClosed, uint32 user,
                                   ui::FocusCause cause) noexcept {
    if (!fill.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (popupAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CloseActionMenu();
    CloseContextMenu();
    ClosePopup();
    popupFill_ = Move(fill);
    return OpenPopupAnchor(graphPoint, Move(onClosed), user, cause);
}

Result<void> GraphCanvas::OpenPopupAnchor(Vec2 graphPoint, Delegate<void()>&& onClosed, uint32 user,
                                          ui::FocusCause cause) noexcept {
    popupClosed_ = Move(onClosed);
    Result<void> opened = popupAnchor_->OpenAt(view_.GraphToPanel(graphPoint), user, cause);
    popupContent_ = {};
    popupFill_ = {};
    if (opened && !popupAnchor_->IsOpen()) {
        opened = Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!opened) {
        popupClosed_ = {};
        Log::Warning(LogGraphView, "A graph canvas popup could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }

    return opened;
}

void GraphCanvas::ClosePopup() noexcept {
    if (popupAnchor_.Get() != nullptr) {
        popupAnchor_->Close();
    }
}

bool GraphCanvas::PopupOpen() const noexcept {
    return popupAnchor_.Get() != nullptr && popupAnchor_->IsOpen();
}

ui::Element* GraphCanvas::OpenedPopup() const noexcept {
    return PopupOpen() ? popupAnchor_->MenuContent() : nullptr;
}

Result<SharedPtr<ui::Element>> GraphCanvas::TakePopup() noexcept {
    if (popupFill_.IsBound()) {
        auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *popupAnchor_);
        if (!context) {
            return Result<SharedPtr<ui::Element>>::Failure(context.Error());
        }

        ui::MenuBuilder menu(context.Value(), popupAnchor_.Get());
        if (auto filled = popupFill_.Execute(menu); !filled) {
            return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
        }

        auto panel = menu.MakePanel();
        if (!panel || panel.Value()->ChildCount() == 0) {
            return Result<SharedPtr<ui::Element>>::Failure(!panel ? panel.Error()
                                                                  : ErrorCode::NotFound);
        }

        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    if (!popupContent_) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    return Result<SharedPtr<ui::Element>>::Success(Move(popupContent_));
}

void GraphCanvas::OnPopupOpenChanged(bool open) noexcept {
    if (!open) {
        // 처리기가 새 팝업을 열 수 있어 먼저 비운다.
        const Delegate<void()> closed = Move(popupClosed_);
        popupClosed_ = {};
        closed.ExecuteIfBound();
    }
}

} // namespace rocks::editor
