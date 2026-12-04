#include "OutputLogView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogOutput{"UiDemo.OutputLog"};
constexpr double RefreshInterval = 0.2;

class ConsoleOutput final : public config::ConsoleSink {
public:
    explicit ConsoleOutput(SharedPtr<LogBuffer> buffer) noexcept : buffer_(Move(buffer)) {
    }

    Result<void> Write(StringView text) noexcept override {
        return buffer_->Append(text);
    }

private:
    SharedPtr<LogBuffer> buffer_;
};
} // namespace

OutputLogView::OutputLogView(Allocator& allocator, SharedPtr<LogBuffer> buffer,
                             config::ConfigContext* config) noexcept
    : Element(allocator), allocator_(allocator), buffer_(Move(buffer)) {
    if (config) {
        console_ = config->MakeConsoleInputPort();
        consoleAvailable_ = true;
    }
}

Result<void> OutputLogView::Initialize(const SharedPtr<TextShaper>& shaper) noexcept {
    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto output =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper, clipboard, true);
    auto input =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper, clipboard, false);
    if (!stack || !output || !input || !buffer_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = output.Value()->Initialize("", NormalFontSize);
    if (ready) {
        ready = input.Value()->Initialize("", NormalFontSize);
    }

    if (ready) {
        auto hint = Text::Invariant(allocator_, "Enter command (help for options)");
        ready = hint ? input.Value()->Editor().SetHintText(hint.Value())
                     : Result<void>::Failure(hint.Error());
    }

    if (ready) {
        output.Value()->Editor().SetReadOnly(true);
        ready =
            output.Value()->Editor().Label().SetLayoutOptions(0, text::TextAlignment::Left, true);
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(output.Value(), Fill(1));
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(input.Value(), {.before = 4});
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    stack_ = stack.Value();
    output_ = output.Value();
    input_ = input.Value();
    input_->Editor().SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            if (reason != TextCommitReason::Enter) {
                return;
            }

            String copy(allocator_);
            if (!copy.TryAssign(text)) {
                return;
            }

            (void)input_->Editor().SetText("");
            Execute(copy.View());
        }));
    Refresh();
    return Result<void>::Success();
}

void OutputLogView::Execute(StringView command) noexcept {
    command = command.TrimAscii();
    if (command.IsEmpty()) {
        return;
    }

    if (command == "clear") {
        buffer_->Clear();
        Refresh();
        return;
    }

    StringBuilder<> line(allocator_);
    if (line.TryAppendFormat("> {}", command)) {
        (void)buffer_->Append(line.View());
    }

    if (command == "help") {
        (void)buffer_->Append("Commands: help, clear, log <message>. Engine console commands are "
                              "forwarded when a ConfigContext is available.");
    } else if (command.StartsWith("log ")) {
        Log::Info(LogOutput, "{Message}", command.SliceBytes(4, command.ByteCount() - 4));
    } else if (consoleAvailable_) {
        auto output = SharedPtr<ConsoleOutput>::TryMake(allocator_, buffer_);
        if (output) {
            auto executed = console_.Execute(command, output.Value());
            if (!executed) {
                StringBuilder<> error(allocator_);
                if (error.TryAppendFormat("Command failed: {}", ErrorCodeName(executed.Error()))) {
                    (void)buffer_->Append(error.View());
                }
            }
        }
    } else {
        (void)buffer_->Append("Engine console is unavailable in this UiDemo session.");
    }

    Refresh();
}

void OutputLogView::Refresh() noexcept {
    if (!output_) {
        return;
    }

    EditableText& editor = output_->Editor();
    const bool atEnd = editor.ScrollOffset() + editor.ViewHeight() >= editor.ContentHeight() - 2;
    if (followTail_) {
        editor.SetScrollOffset(editor.ContentHeight());
        followTail_ = false;
    }

    String text(allocator_);
    auto changed = buffer_->Read(text, revision_);
    if (changed && changed.Value() && editor.SetText(text.View())) {
        followTail_ = atEnd;
    }
}

void OutputLogView::OnUiHostServicesChanged() noexcept {
    timer_.Reset();
    Element::OnUiHostServicesChanged();
}

Vec2 OutputLogView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> OutputLogView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    if (arranged && !timer_) {
        Application* app = Application::Find(*this);
        SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
        if (app && self) {
            auto timer =
                app->StartTimer(self, RefreshInterval,
                                Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); }));
            if (timer) {
                timer_ = Move(timer.Value());
            }
        }
    }

    return arranged;
}

EditableTextBox* OutputLogView::Input() const noexcept {
    return input_.Get();
}

EditableTextBox* OutputLogView::Output() const noexcept {
    return output_.Get();
}

} // namespace rocks::ui::gallery
