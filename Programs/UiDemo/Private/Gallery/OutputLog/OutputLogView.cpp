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
constexpr double RefreshInterval = OutputLogRefreshSeconds;
// 끝에서 이 픽셀 안이면 끝에 있다고 본다(줄 높이 반올림 여유).
constexpr float TailSnapTolerance = 2.0f;
// 입력과 출력 사이 간격이다.
constexpr float InputGap = 4.0f;
constexpr StringView LogCommandPrefix = "log ";
constexpr StringView InputHint = "Enter command (help for options)";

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

// 버퍼에 줄을 더하고 실패하면 남긴다(할당 실패 — 줄 하나를 잃는다).
void AppendLine(LogBuffer& buffer, StringView line) noexcept {
    if (auto added = buffer.Append(line); !added) {
        Log::Warning(LogOutput, "An Output Log line could not be stored: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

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
    if (!buffer_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto output =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper, clipboard, true);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    auto input =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper, clipboard, false);
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    auto ready = output.Value()->Initialize("", NormalFontSize);
    if (ready) {
        ready = input.Value()->Initialize("", NormalFontSize);
    }

    if (ready) {
        auto hint = Text::Invariant(allocator_, InputHint);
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
        ready = stack.Value()->TryAddSlot(input.Value(), {.before = InputGap});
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
            if (auto copied = copy.TryAssign(text); !copied) {
                Log::Warning(LogOutput, "The console command could not be copied: {Error}",
                             ErrorCodeName(copied.Error()));
                return;
            }

            if (auto cleared = input_->Editor().SetText(""); !cleared) {
                Log::Warning(LogOutput, "The console input could not be cleared: {Error}",
                             ErrorCodeName(cleared.Error()));
            }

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
        AppendLine(*buffer_, line.View());
    }

    if (command == "help") {
        AppendLine(*buffer_, "Commands: help, clear, log <message>. Engine console commands are "
                             "forwarded when a ConfigContext is available.");
    } else if (command.StartsWith(LogCommandPrefix)) {
        Log::Info(LogOutput, "{Message}",
                  command.SliceBytes(LogCommandPrefix.ByteCount(),
                                     command.ByteCount() - LogCommandPrefix.ByteCount()));
    } else if (consoleAvailable_) {
        auto output = SharedPtr<ConsoleOutput>::TryMake(allocator_, buffer_);
        if (!output) {
            Log::Warning(LogOutput, "The console output could not be created: {Error}",
                         ErrorCodeName(output.Error()));
        } else if (auto executed = console_.Execute(command, output.Value()); !executed) {
            StringBuilder<> error(allocator_);
            if (error.TryAppendFormat("Command failed: {}", ErrorCodeName(executed.Error()))) {
                AppendLine(*buffer_, error.View());
            }
        }
    } else {
        AppendLine(*buffer_, "Engine console is unavailable in this UiDemo session.");
    }

    Refresh();
}

void OutputLogView::Refresh() noexcept {
    if (!output_) {
        return;
    }

    EditableText& editor = output_->Editor();
    const bool atEnd =
        editor.ScrollOffset() + editor.ViewHeight() >= editor.ContentHeight() - TailSnapTolerance;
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
    // 붙은 창의 Application에서 새로 읽기 타이머를 시작한다(창이 바뀌면 다시).
    timer_.Reset();
    Element::OnUiHostServicesChanged();
    Application* app = Application::Find(*this);
    SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || self.Get() != this) {
        return;
    }

    auto timer = app->StartTimer(self, RefreshInterval,
                                 Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogOutput, "The Output Log refresh timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

Vec2 OutputLogView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> OutputLogView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
}

EditableTextBox* OutputLogView::Input() const noexcept {
    return input_.Get();
}

EditableTextBox* OutputLogView::Output() const noexcept {
    return output_.Get();
}

} // namespace rocks::ui::gallery
