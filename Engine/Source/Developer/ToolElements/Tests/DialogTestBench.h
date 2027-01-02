#pragma once

#include "../../../Runtime/UiFramework/Tests/BasicsBench.h"

#include <Input/InputTypes.h>
#include <UiCore/ModalWindowService.h>
#include <UiFramework/Layout/SizeBox.h>

// 대화상자 시험 공용 틀이다(Docs/Design/UiToolkit 41.3절 a3b). 모달 서비스는 가짜다 — 연 내용을
// 두 번째 Application(대화상자 창)의 루트로 두고 열림·닫힘을 센다.

namespace rocks::ui {

inline constexpr Vec2 DialogTestViewport{600, 400};

class FakeModalService final : public ModalWindowService {
public:
    FakeModalService(Allocator& allocator, Application& ownerApp, Application& dialogApp) noexcept
        : title(allocator), ownerApp_(ownerApp), dialogApp_(dialogApp) {
    }

    Result<ModalWindowId> OpenModal(ModalWindowRequest&& request,
                                    const SharedPtr<Element>& content) noexcept override {
        // 실제 창 호스트처럼 다른 창에 붙은 내용(닫혀 아직 빠지지 않은 창 포함)은 받지 않는다.
        if (!content || content->Parent() || content->FindUiHostServices()) {
            return Result<ModalWindowId>::Failure(ErrorCode::InvalidArgument);
        }

        // 실제 창 호스트처럼 제목을 owner 창의 언어로 푼다(해석 실패는 원문 패턴으로 연다 — 메모리
        // 부족만 실패). 상태를 바꾸기 전에 푼다.
        title.Clear();
        if (request.title.IsValid() && ownerApp_.GetRoot()) {
            auto resolved = ownerApp_.GetRoot()->ResolveDisplayText(request.title, title);
            if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
                return Result<ModalWindowId>::Failure(resolved.Error());
            }
        }

        size = request.size;
        resizable = request.resizable;
        onCloseRequested = Move(request.onCloseRequested);
        onRemoved = Move(request.onRemoved);
        content_ = content;
        removing_ = false;
        dialogApp_.SetRoot(content);
        dialogApp_.SetWindowKeyTarget(content);
        ++opens;
        open = ++nextId_;
        return Result<ModalWindowId>::Success(open);
    }

    Result<void> CloseModal(ModalWindowId id) noexcept override {
        if (id == 0 || id != open) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 창은 다음 프레임에 빠진다(창 호스트와 같다 — 키 처리 중에 루트를 바꾸지 않는다).
        ++closes;
        open = 0;
        onCloseRequested.Unbind();
        onRemoved.Unbind();
        removing_ = true;
        return Result<void>::Success();
    }

    // 호스트가 CloseModal 없이 창을 뺀 것과 같다(owner 창이 빠짐 — 다음 프레임에 떼고 알린다).
    void RemoveByHost() noexcept {
        Delegate<void()> callback = Move(onRemoved);
        open = 0;
        onCloseRequested.Unbind();
        removing_ = true;
        Flush();
        callback.ExecuteIfBound();
    }

    // 닫힌 창의 내용을 뗀다(DialogBench::DialogFrame이 프레임 앞에 부른다).
    void Flush() noexcept {
        if (removing_ && open == 0) {
            dialogApp_.SetRoot({});
            content_ = nullptr;
        }

        removing_ = false;
    }

    // 대화상자 창에 내용이 붙어 있는지다(닫힘 뒤 Flush 전에는 아직 붙어 있다).
    bool HasContent() const noexcept {
        return static_cast<bool>(content_);
    }

    // 창 X를 누른 것과 같다(받는 쪽이 없으면 바로 닫는다).
    void RequestClose() noexcept {
        if (onCloseRequested.IsBound()) {
            Delegate<void()> callback = Move(onCloseRequested);
            callback.Execute();
            if (open != 0 && !onCloseRequested.IsBound()) {
                // 받는 쪽이 닫지 않았다.
                onCloseRequested = Move(callback);
            }
        } else {
            (void)CloseModal(open);
        }
    }

    String title;
    Vec2 size{};
    bool resizable = true;
    Delegate<void()> onCloseRequested{};
    Delegate<void()> onRemoved{};
    ModalWindowId open = 0;
    int32 opens = 0;
    int32 closes = 0;

private:
    Application& ownerApp_;
    Application& dialogApp_;
    SharedPtr<Element> content_;
    ModalWindowId nextId_ = 0;
    bool removing_ = false;
};

struct DialogBench {
    BasicsBench owner;
    Application dialogApp{owner.allocator};
    SharedPtr<FakeModalService> service;
    SharedPtr<SizeBox> opener;

    // 여는 쪽 창(owner)과 대화상자 창에 같은 가짜 서비스를 단다. withService가 거짓이면 달지
    // 않는다.
    bool Make(bool withService = true) noexcept {
        owner.shaper = MakeShaper(owner.allocator);
        auto made = SharedPtr<FakeModalService>::TryMake(owner.allocator, owner.allocator,
                                                         owner.app, dialogApp);
        auto box = SharedPtr<SizeBox>::TryMake(owner.allocator, owner.allocator);
        if (!owner.shaper || !made || !box) {
            return false;
        }

        service = made.Value();
        opener = box.Value();
        dialogApp.SetClock(owner.clock.Function());
        if (withService && (!owner.app.SetModalWindowService(service) ||
                            !dialogApp.SetModalWindowService(service))) {
            return false;
        }

        return owner.Make(opener);
    }

    bool DialogFrame() noexcept {
        service->Flush();
        // 닫혀 뗀 뒤에는 그릴 창이 없다(창 호스트가 창을 뺀다).
        if (!dialogApp.GetRoot()) {
            return true;
        }

        dialogApp.BeginFrame();
        return static_cast<bool>(
            dialogApp.UpdatePaintCache(Geometry::Root(DialogTestViewport, {}), 1));
    }

    // 대화상자 창에 키를 누르고 뗀다.
    bool Key(input::Key key) noexcept {
        auto down = dialogApp.RouteKey(0, input::InputEvent::KeyDown(key));
        auto up = dialogApp.RouteKey(0, input::InputEvent::KeyUp(key));
        return static_cast<bool>(down) && static_cast<bool>(up);
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = BasicsBench::Center(element);
        return static_cast<bool>(dialogApp.RoutePointer({PointerEventType::Down, at})) &&
               static_cast<bool>(dialogApp.RoutePointer({PointerEventType::Up, at}));
    }
};

} // namespace rocks::ui
