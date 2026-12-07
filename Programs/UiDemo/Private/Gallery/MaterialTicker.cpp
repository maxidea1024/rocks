#include "MaterialTicker.h"

#include "../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui::gallery {

MaterialTicker::MaterialTicker(Allocator& allocator) noexcept : Element(allocator) {
}

void MaterialTicker::SetTarget(const SharedPtr<Element>& target) noexcept {
    target_ = WeakPtr<Element>(target);
}

void MaterialTicker::SetOnAttached(Delegate<void()>&& attached) noexcept {
    onAttached_ = Move(attached);
}

void MaterialTicker::SetOnDetached(Delegate<void()>&& detached) noexcept {
    onDetached_ = Move(detached);
}

bool MaterialTicker::IsTicking() const noexcept {
    return static_cast<bool>(timer_);
}

Vec2 MaterialTicker::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> MaterialTicker::Arrange(const Geometry& geometry) noexcept {
    auto arranged = Element::Arrange(geometry);
    if (!arranged) {
        return arranged;
    }

    Application* app = Application::Find(*this);
    if ((timer_ || poll_) && IsBoundTo(app)) {
        return arranged;
    }

    // 다른 Application(캡처·시험 앱 뒤의 실제 창, 다른 창으로 뗀 탭)이면 옛 타이머를 놓는다.
    StopTicking();
    poll_.Reset();
    context_.Reset();
    if (app == nullptr) {
        return arranged;
    }

    if (IsOnActivePath()) {
        StartTicking(*app);
    } else {
        StartPolling(*app);
    }

    return arranged;
}

void MaterialTicker::StartTicking(Application& app) noexcept {
    SharedPtr<Element> self = Self(app);
    auto context = app.WeakContext();
    if (!self || !context) {
        return;
    }

    // 타이머를 못 만들면(메모리 부족) 다음 배치·간격이 다시 시도한다 — 그동안 시간 머티리얼은 다른
    // 무효화가 있을 때만 흐른다.
    auto timer = app.StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Tick(); }));
    if (!timer) {
        Log::Warning(LogUiDemo, "UI material ticker could not start its frame timer: {Error}",
                     timer.Error());
        return;
    }

    timer_ = Move(timer.Value());
    poll_.Reset();
    context_ = Move(context.Value());
    onAttached_.ExecuteIfBound();
}

void MaterialTicker::StartPolling(Application& app) noexcept {
    SharedPtr<Element> self = Self(app);
    auto context = app.WeakContext();
    if (!self || !context) {
        return;
    }

    auto poll = app.StartTimer(self, MaterialTickerHiddenPollSeconds,
                               Delegate<void()>::CreateLambda([this]() noexcept { Poll(); }));
    if (!poll) {
        Log::Warning(LogUiDemo, "UI material ticker could not start its hidden poll: {Error}",
                     poll.Error());
        return;
    }

    poll_ = Move(poll.Value());
    context_ = Move(context.Value());
}

void MaterialTicker::Tick() noexcept {
    // 숨은 탭(ActiveChildren 밖)이면 놓고 간격 타이머로 다시 보이기를 기다린다.
    if (!IsOnActivePath()) {
        Application* app = BoundApplication();
        StopTicking();
        if (app != nullptr) {
            StartPolling(*app);
        }

        return;
    }

    if (auto target = target_.Lock()) {
        target->InvalidatePaint();
    }
}

void MaterialTicker::Poll() noexcept {
    // 간격 타이머는 키 경로가 활성일 때만 실행되지만 ActiveChildren 경로를 다시 확인한다.
    Application* app = BoundApplication();
    if (app != nullptr && IsOnActivePath()) {
        StartTicking(*app);
    }
}

void MaterialTicker::StopTicking() noexcept {
    if (!timer_) {
        return;
    }

    timer_.Reset();
    onDetached_.ExecuteIfBound();
}

Application* MaterialTicker::BoundApplication() const noexcept {
    auto bound = context_.Lock();
    return bound ? *bound : nullptr;
}

SharedPtr<Element> MaterialTicker::Self(Application& app) const noexcept {
    SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : app.GetRoot();
    return self.Get() == this ? self : SharedPtr<Element>{};
}

bool MaterialTicker::IsOnActivePath() const noexcept {
    const Element* node = this;
    for (const Element* parent = node->Parent(); parent != nullptr; parent = parent->Parent()) {
        bool active = false;
        for (const SharedPtr<Element>& child : parent->ActiveChildren()) {
            active = active || child.Get() == node;
        }

        if (!active) {
            return false;
        }

        node = parent;
    }

    return true;
}

bool MaterialTicker::IsBoundTo(const Application* app) const noexcept {
    auto bound = context_.Lock();
    return app != nullptr && bound && *bound == app;
}

} // namespace rocks::ui::gallery
