#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>
#include <Engine/EngineBlockingSection.h>
#include <Engine/EngineLog.h>
#include <Platform/Clock.h>
#include <TraceCapture/TraceMark.h>

namespace rocks {

namespace {

constexpr double NanosecondsPerMillisecond = 1.0e6;

} // namespace

EngineBlockingSection::EngineBlockingSection(Engine& engine, const char* reason) noexcept
    : engine_(engine), reason_(reason) {
    if (engine.ownerThread_ != platform::CurrentThreadId() || engine.worldTicking_ ||
        engine.blockingAllowed_) {
        return;
    }

    engine.blockingAllowed_ = true;
    open_ = true;
    openedAt_ = platform::MonotonicNanoseconds();
}

EngineBlockingSection::~EngineBlockingSection() {
    if (!open_) {
        return;
    }

    engine_.blockingAllowed_ = false;
    const uint64 elapsed = platform::MonotonicNanoseconds() - openedAt_;
    ROCKS_TRACE_MARK("Engine blocking section {} {} ns", StringView(reason_), elapsed);
    Log::Debug(LogEngine, "Blocking section {Reason} took {Milliseconds} ms (in frame: {InFrame})",
               reason_, static_cast<double>(elapsed) / NanosecondsPerMillisecond,
               engine_.IsInFrame());
}

} // namespace rocks
