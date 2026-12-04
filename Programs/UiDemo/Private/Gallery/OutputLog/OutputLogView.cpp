#include "OutputLogView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogEvent.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Logs/OutputLog.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogOutput{"UiDemo.OutputLog"};
// 명령 메아리·답의 분류다.
constexpr StringView ConsoleCategory = "Console";
constexpr StringView LogCommandName = "log";
// 제안할 견본 명령 이름이다.
constexpr StringView GalleryCommands[] = {"help", "clear", "log "};
// 기억하는 명령 이력 수다(넘으면 가장 오래된 것부터 버린다 — UE 콘솔 이력처럼 상한을 둔다).
constexpr usize GalleryCommandHistoryLimit = 64;

// 명령 답 한 줄을 sink에 바로 쓴다(분류 "Console").
Result<void> WriteConsoleLine(RingLogSink& sink, StringView text) noexcept {
    LogEvent event;
    event.level = LogLevel::Info;
    event.category = ConsoleCategory;
    event.message = text;
    return sink.Write(event);
}

// 엔진 콘솔 답을 받는다. 답이 늦게 와도 되게 sink를 공유로 쥔다(뷰보다 오래 살 수 있다). Main이
// RemoveSink한 뒤에 온 답은 sink에만 남아 이미 닫힌 화면에는 보이지 않는다.
class ConsoleOutput final : public config::ConsoleSink {
public:
    explicit ConsoleOutput(SharedPtr<RingLogSink> sink) noexcept : sink_(Move(sink)) {
    }

    Result<void> Write(StringView text) noexcept override {
        return WriteConsoleLine(*sink_, text);
    }

private:
    SharedPtr<RingLogSink> sink_;
};

bool EqualsFolded(StringView a, StringView b) noexcept;

bool StartsWithFolded(StringView text, StringView prefix) noexcept {
    if (prefix.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize i = 0; i < prefix.ByteCount(); ++i) {
        char a = text.Data()[i];
        char b = prefix.Data()[i];
        a = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
        b = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
        if (a != b) {
            return false;
        }
    }

    return true;
}

bool EqualsFolded(StringView a, StringView b) noexcept {
    return a.ByteCount() == b.ByteCount() && StartsWithFolded(a, b);
}

} // namespace

OutputLogView::OutputLogView(Allocator& allocator, SharedPtr<RingLogSink> sink,
                             config::ConfigContext* config) noexcept
    : Element(allocator), allocator_(allocator), sink_(Move(sink)), history_(allocator) {
    if (config) {
        console_ = config->MakeConsoleInputPort();
        consoleAvailable_ = true;
    }
}

Result<void> OutputLogView::Initialize(const SharedPtr<TextShaper>& shaper) noexcept {
    if (!sink_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto log = SharedPtr<OutputLog>::TryMake(allocator_, allocator_, shaper, clipboard);
    if (!log) {
        return Result<void>::Failure(log.Error());
    }

    OutputLogView* self = this;
    auto ready = log.Value()->Initialize(
        {.sink = sink_,
         .onCommand = Delegate<void(StringView)>::CreateLambda(
             [self](StringView command) noexcept { self->Execute(command); }),
         .onSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [](StringView text, Array<String>& out) noexcept {
                 for (StringView name : GalleryCommands) {
                     if (!StartsWithFolded(name, text)) {
                         continue;
                     }

                     String suggestion(out.GetAllocator());
                     if (!suggestion.TryAssign(name) || !out.TryPushBack(Move(suggestion))) {
                         Log::Warning(LogOutput, "A console suggestion could not be listed");
                         return;
                     }
                 }
             }),
         .onHistory =
             SuggestionTextBox::HistoryFactory::CreateLambda([self](Array<String>& out) noexcept {
                 for (const String& command : self->history_) {
                     String copy(out.GetAllocator());
                     if (!copy.TryAssign(command.View()) || !out.TryPushBack(Move(copy))) {
                         Log::Warning(LogOutput, "The console history could not be listed");
                         return;
                     }
                 }
             })});
    if (ready) {
        ready = TryAddChild(log.Value());
    }

    if (ready) {
        log_ = log.Value();
    }

    return ready;
}

void OutputLogView::WriteLine(StringView text) noexcept {
    if (auto written = WriteConsoleLine(*sink_, text); !written) {
        Log::Warning(LogOutput, "An Output Log line could not be stored: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

void OutputLogView::Execute(StringView command) noexcept {
    command = command.TrimAscii();
    if (command.IsEmpty()) {
        return;
    }

    // 연속 같은 명령은 한 번만 기억하고, 상한을 넘으면 가장 오래된 것을 버린다.
    const bool repeated = !history_.IsEmpty() && history_[history_.Size() - 1].View() == command;
    if (!repeated) {
        if (history_.Size() == GalleryCommandHistoryLimit) {
            // 비어 있지 않은 배열의 맨 앞이라 실패하지 않는다.
            (void)history_.TryRemoveAt(0);
        }

        String remembered(allocator_);
        if (!remembered.TryAssign(command) || !history_.TryPushBack(Move(remembered))) {
            Log::Warning(LogOutput, "A console command could not be added to the history");
        }
    }

    // 명령 이름은 대소문자를 가리지 않는다(제안과 같다).
    const usize space = command.Find(" ");
    const StringView name = space == IndexNone ? command : command.SliceBytes(0, space);
    if (EqualsFolded(name, "clear")) {
        if (log_) {
            log_->ClearLog();
        }

        return;
    }

    StringBuilder<> line(allocator_);
    if (auto echoed = line.TryAppendFormat("> {}", command); echoed) {
        WriteLine(line.View());
    } else {
        Log::Warning(LogOutput, "A console command echo could not be built: {Error}",
                     ErrorCodeName(echoed.Error()));
    }

    if (EqualsFolded(name, "help")) {
        WriteLine("Commands: help, clear, log <message>. Engine console commands are forwarded "
                  "when a ConfigContext is available.");
    } else if (EqualsFolded(name, LogCommandName)) {
        const StringView message =
            space == IndexNone
                ? StringView{}
                : command.SliceBytes(space + 1, command.ByteCount() - space - 1).TrimAscii();
        if (message.IsEmpty()) {
            WriteLine("Usage: log <message>");
        } else {
            Log::Info(LogOutput, "{Message}", message);
        }
    } else if (consoleAvailable_) {
        auto output = SharedPtr<ConsoleOutput>::TryMake(allocator_, sink_);
        if (!output) {
            Log::Warning(LogOutput, "The console output could not be created: {Error}",
                         ErrorCodeName(output.Error()));
        } else if (auto executed = console_.Execute(command, output.Value()); !executed) {
            StringBuilder<> error(allocator_);
            if (auto built =
                    error.TryAppendFormat("Command failed: {}", ErrorCodeName(executed.Error()));
                built) {
                WriteLine(error.View());
            } else {
                Log::Warning(LogOutput, "A console failure line could not be built: {Error}",
                             ErrorCodeName(built.Error()));
            }
        }
    } else {
        WriteLine("Engine console is unavailable in this UiDemo session.");
    }

    if (log_) {
        log_->Refresh();
    }
}

bool OutputLogView::HasLine(StringView text) const noexcept {
    if (!log_) {
        return false;
    }

    for (usize i = 0; i < log_->VisibleLineCount(); ++i) {
        if (log_->VisibleLineText(i).Find(text, StringComparison::CaseSensitive) != IndexNone) {
            return true;
        }
    }

    return false;
}

OutputLog* OutputLogView::LogPart() const noexcept {
    return log_.Get();
}

Vec2 OutputLogView::ComputeDesiredSize(float) const noexcept {
    return log_ ? log_->GetDesiredSize() : Vec2{};
}

Result<void> OutputLogView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!log_) {
        return Result<void>::Success();
    }

    return log_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui::gallery
