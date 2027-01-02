#pragma once

#include <UiCore/TextInputService.h>

// 텍스트 입력 서비스 시험 대역이다(Docs/Design/UiToolkit 22.12절 — UiFramework, GraphView,
// ToolElements 시험이 함께 쓴다).

namespace rocks::ui {

// 플랫폼처럼 Deactivate가 만들던 글자를 확정하는 시험 텍스트 입력 서비스다(19.2절).
class CompletingTextInput final : public TextInputService {
public:
    void Activate(TextInputContext& context) noexcept override {
        active = &context;
        ++activations;
    }

    void Deactivate(TextInputContext& context) noexcept override {
        if (active == &context && context.IsComposing()) {
            context.EndComposition();
        }

        active = active == &context ? nullptr : active;
        ++deactivations;
    }

    void CancelComposition(TextInputContext&) noexcept override {
        ++cancels;
    }

    void NotifyLayoutChanged(TextInputContext&) noexcept override {
    }

    void Process(uint32) noexcept override {
        ++processed;
        if (commitOnProcess && active) {
            active->EndComposition();
        }
    }

    TextInputContext* active = nullptr;
    // 켜면 기록을 처리할 때 만들던 글자를 확정한다.
    bool commitOnProcess = false;
    uint32 activations = 0;
    uint32 deactivations = 0;
    uint32 cancels = 0;
    uint32 processed = 0;
};

} // namespace rocks::ui
