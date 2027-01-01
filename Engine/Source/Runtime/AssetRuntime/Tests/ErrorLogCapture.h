#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <string.h>

// 시험 동안 나온 Error 로그의 문구를 모은다.
namespace rocks::asset_test {

// Error 로그 문구를 앞에서부터 MaxRecords개 둔다.
class ErrorLogSink final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 8;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 살아 있는 동안 Manual LogSystem을 설치해 로그를 모은다. 앞 시험이 남긴 알림은 버린다.
//
// 사용 예:
//   ErrorLogCapture logs;
//   CHECK(!LoadBrokenPackage());
//   CHECK(logs.AnyErrorHas("hand", "DeclaredAsset"));
struct ErrorLogCapture {
    ErrorLogCapture() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, sink)) {
    }

    static LogSystem& Started(LogSystem& logs, ErrorLogSink& sink) noexcept {
        {
            SystemAllocator resetAllocator;
            LogSystem reset(resetAllocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(sink)) {
            platform::Fatal("Manual log system did not start");
        }

        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 두 글이 모두 든 Error 문구가 있는지다(대소문자를 가린다).
    bool AnyErrorHas(StringView first, StringView second) noexcept {
        (void)logs.Pump();
        for (uint32 index = 0; index < sink.count; ++index) {
            const StringView message(sink.messages[index]);
            if (message.Contains(first, StringComparison::CaseSensitive) &&
                message.Contains(second, StringComparison::CaseSensitive)) {
                return true;
            }
        }

        return false;
    }

    SystemAllocator allocator;
    ErrorLogSink sink;
    LogSystem logs;
    LogInstallScope installed;
};

} // namespace rocks::asset_test
