#include "LevelNavigationDisplay.h"

#include "../LevelEditorLog.h"

#include <Config/ConfigContext.h>
#include <Config/ConsoleSettings.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

constexpr StringView LevelNavigationShowLine = "navigation.draw true";
constexpr StringView LevelNavigationHideLine = "navigation.draw false";

// 콘솔 처리가 쓴 글(거부한 까닭 등)을 로그로 보낸다.
class LevelNavigationSink final : public config::ConsoleSink {
public:
    Result<void> Write(StringView text) noexcept override {
        const StringView line = text.TrimAscii();
        if (!line.IsEmpty()) {
            Log::Info(LogLevelEditor, "{Line}", line);
        }

        return Result<void>::Success();
    }
};

} // namespace

LevelNavigationDisplay::LevelNavigationDisplay(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

LevelNavigationDisplay::~LevelNavigationDisplay() noexcept = default;

void LevelNavigationDisplay::Attach(config::ConfigContext* settings) noexcept {
    settings_ = settings;
    queued_ = {};
    shown_ = IsShown();
}

bool LevelNavigationDisplay::IsAvailable() const noexcept {
    return settings_ != nullptr &&
           settings_->FindConsoleSetting(LevelNavigationDrawVariable).IsOk();
}

bool LevelNavigationDisplay::IsShown() const noexcept {
    if (settings_ == nullptr) {
        return false;
    }

    const auto id = settings_->FindConsoleSetting(LevelNavigationDrawVariable);
    return id && settings_->ConsoleValue(id.Value()).boolean;
}

void LevelNavigationDisplay::Toggle() noexcept {
    SetShown(!(queued_ ? *queued_ : IsShown()));
}

void LevelNavigationDisplay::SetShown(bool shown) noexcept {
    if (settings_ == nullptr) {
        return;
    }

    if (shown == (queued_ ? *queued_ : IsShown())) {
        return;
    }

    if (!sink_) {
        auto sink = SharedPtr<LevelNavigationSink>::TryMake(allocator_);
        if (!sink) {
            Log::Warning(LogLevelEditor, "The navigation display could not be changed ({Error})",
                         ErrorCodeName(sink.Error()));
            return;
        }

        sink_ = Move(sink.Value());
    }

    const auto queued = settings_->ExecuteConsoleLine(
        shown ? LevelNavigationShowLine : LevelNavigationHideLine, sink_);
    if (!queued) {
        Log::Warning(LogLevelEditor, "The navigation display could not be changed ({Error})",
                     ErrorCodeName(queued.Error()));
        return;
    }

    if (queued.Value() != config::ConsoleLineResult::Queued) {
        Log::Warning(LogLevelEditor,
                     "The navigation display could not be changed (the console refused {Name})",
                     LevelNavigationDrawVariable);
        return;
    }

    queued_ = shown;
}

bool LevelNavigationDisplay::HasChanged() noexcept {
    queued_ = {};
    const bool shown = IsShown();
    const bool changed = shown != shown_;
    shown_ = shown;
    return changed;
}

} // namespace rocks::editor
