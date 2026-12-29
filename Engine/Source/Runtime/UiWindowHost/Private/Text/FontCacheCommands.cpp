#include "FontCacheCommands.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Platform/Atomics.h>
#include <PlatformWindow/Window.h>

namespace rocks::ui {

namespace {

platform::Atomic<uint64> flushRequests{0};
platform::Atomic<uint64> statDumpRequests{0};

// 요청을 올리고, 쉬고 있는 창 루프를 깨워 다음 프레임이 바로 오게 한다.
Result<void> RequestFontCache(platform::Atomic<uint64>& requests, cvar::CommandContext& context,
                              StringView answer) noexcept {
    requests.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    platform::WakeMessageWait();
    return context.Write(answer);
}

Result<void> RunFlushFontCache(cvar::CommandContext& context) noexcept {
    return RequestFontCache(flushRequests, context,
                            "The glyph caches are flushed on the next frame\n");
}

Result<void> RunDumpFontCacheStats(cvar::CommandContext& context) noexcept {
    return RequestFontCache(statDumpRequests, context,
                            "The glyph cache contents are logged on the next frame\n");
}

constinit cvar::ConsoleCommand FlushFontCacheCommand =
    cvar::Command<&RunFlushFontCache>("ui.font.flush_cache")
        .Help("Flush the glyph caches of every font service on the next frame (UE "
              "Slate.FlushFontCache)");

constinit cvar::ConsoleCommand DumpFontCacheStatsCommand =
    cvar::Command<&RunDumpFontCacheStats>("ui.font.dump_cache_stats")
        .Help("Log the glyph count, texture usage and per-face contents of every glyph cache on "
              "the next frame (UE Slate.DumpFontCacheStats)");

} // namespace

FontCacheRequests ReadFontCacheRequests() noexcept {
    return {.flushes = flushRequests.Load<platform::MemoryOrder::Relaxed>(),
            .statDumps = statDumpRequests.Load<platform::MemoryOrder::Relaxed>()};
}

Result<void> RegisterFontCacheCommands(config::ConfigContext& context) noexcept {
    return context.Register(FlushFontCacheCommand, DumpFontCacheStatsCommand);
}

} // namespace rocks::ui
