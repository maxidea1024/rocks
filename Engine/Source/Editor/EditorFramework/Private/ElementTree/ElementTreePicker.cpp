#include "ElementTreePicker.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

ElementTreePicker::ElementTreePicker(Allocator& allocator, ui::UiWindowSet& windows) noexcept
    : windows_(windows), hooks_(allocator), live_(allocator) {
}

ElementTreePicker::~ElementTreePicker() noexcept {
    // 소멸은 콜백을 부르지 않는다(본체가 이미 사라지는 중일 수 있다).
    callbacks_ = {};
    Stop();
}

void ElementTreePicker::SetCallbacks(Callbacks&& callbacks) noexcept {
    callbacks_ = Move(callbacks);
}

Result<void> ElementTreePicker::Start() noexcept {
    if (state_ != State::Idle) {
        RemoveHooks();
        state_ = State::Idle;
    }

    if (auto collected = windows_.CollectWindows(live_); !collected) {
        return collected;
    }

    ElementTreePicker* self = this;
    Result<void> stored = Result<void>::Success();
    for (usize index = 0; stored && index < live_.Size(); ++index) {
        ui::UiWindow* window = live_[index];
        // 고르는 동안 누름을 소비하는 에디터 도구라 Editor 구간이다(UiToolkit 48.4절).
        auto id = window->App().AddInputPreprocessor(
            ui::Application::InputPreprocessor::CreateLambda(
                [self, window](const ui::InputPreview& input) noexcept {
                    return self->Preview(*window, input);
                }),
            {.stage = ui::InputPreprocessorStage::Editor});
        stored = id ? hooks_.TryPushBack({.window = window, .id = id.Value()})
                    : Result<void>::Failure(id.Error());
        if (!stored && id) {
            window->App().RemoveInputPreprocessor(id.Value());
        }
    }

    // 실패면 이미 단 것을 뗀다(RemoveHooks가 live_를 다시 모으므로 돌기가 끝난 뒤에).
    if (!stored) {
        RemoveHooks();
        return stored;
    }

    state_ = State::Picking;
    return Result<void>::Success();
}

void ElementTreePicker::Stop() noexcept {
    const bool picking = state_ == State::Picking;
    RemoveHooks();
    state_ = State::Idle;
    if (picking) {
        callbacks_.onStop.ExecuteIfBound();
    }
}

bool ElementTreePicker::Preview(ui::UiWindow& window, const ui::InputPreview& input) noexcept {
    const ui::PointerEvent* pointer = input.pointer;
    if (state_ == State::Releasing) {
        if (pointer == nullptr) {
            return false;
        }

        // 놓음을 놓쳤다(다른 창에서 놓았거나 OS가 삼켰다) — 기다림을 끝내고 이 누름은 지나간다.
        if (pointer->type == ui::PointerEventType::Down) {
            RemoveHooks();
            state_ = State::Idle;
            return false;
        }

        const bool released = &window == pressedWindow_ && pointer->pointerId == pressedPointer_ &&
                              (pointer->type == ui::PointerEventType::Up ||
                               pointer->type == ui::PointerEventType::Cancel);
        if (!released) {
            return false;
        }

        RemoveHooks();
        state_ = State::Idle;
        // Up은 소비하고(누른 자리 단추가 눌리지 않게) Cancel은 앱이 정리하게 지나간다.
        return pointer->type == ui::PointerEventType::Up;
    }

    if (state_ != State::Picking) {
        return false;
    }

    // 고르기 중 키는 창 요소로 가지 않는다. Esc 누름은 고르기를 끝낸다(UE 반사기와 같다).
    if (input.key != nullptr) {
        if (input.key->type == input::InputEventType::KeyDown &&
            input.key->key == input::Key::Escape) {
            Stop();
        }

        return true;
    }

    if (pointer == nullptr) {
        return false;
    }

    switch (pointer->type) {
    case ui::PointerEventType::Move:
        callbacks_.onHover.ExecuteIfBound(window, window.App().HitTest(pointer->position));
        return false;
    case ui::PointerEventType::Down: {
        // 콜백이 Start·Stop을 부를 수 있으니 상태를 먼저 바꾼다.
        state_ = State::Releasing;
        pressedWindow_ = &window;
        pressedPointer_ = pointer->pointerId;
        callbacks_.onPick.ExecuteIfBound(window, window.App().HitTest(pointer->position));
        return true;
    }
    default:
        return false;
    }
}

void ElementTreePicker::RemoveHooks() noexcept {
    if (hooks_.IsEmpty()) {
        return;
    }

    if (auto collected = windows_.CollectWindows(live_); !collected) {
        // 살아 있는 창을 가릴 수 없다 — 떼지 못한 전처리기는 이 객체를 가리킨 채 남는다.
        Log::Error(LogEditorFramework,
                   "The Element Tree picker could not list the windows to unhook ({Error})",
                   ErrorCodeName(collected.Error()));
        hooks_.Clear();
        return;
    }

    for (const Hook& hook : hooks_) {
        for (ui::UiWindow* window : live_) {
            if (window == hook.window) {
                window->App().RemoveInputPreprocessor(hook.id);
                break;
            }
        }
    }

    hooks_.Clear();
    pressedWindow_ = nullptr;
}

} // namespace rocks::editor
