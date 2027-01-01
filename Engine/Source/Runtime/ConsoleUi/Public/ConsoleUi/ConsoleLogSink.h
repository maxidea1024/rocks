#pragma once

#include <Config/ConsoleSettings.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Diagnostics/LogRecord.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// 콘솔 입력과 그 출력의 로그 분류다(Output Log의 Console 분류).
inline constexpr LogCategory LogConsole{"Console"};

// 콘솔 출력을 로그로 보내는 sink다(Docs/Design/RocksStrata 44.4.3 2). 줄마다 기록 하나다. 입력을
// 처리하는 동안(Hold–Release)에는 모아 두었다가 결과가 정한 수준으로 남기고 — 거부한 까닭이
// Warning이 된다 — 그 밖(다음 Sync에 실행한 명령의 출력)에는 바로 Info로 남긴다. 게임 lane에서만
// 쓴다(콘솔 화면은 다른 스레드에서 콘솔 줄을 넣지 않는다).
//
// 사용 예:
//   sink->Hold();
//   auto result = config.ExecuteConsoleLine(line, sink);
//   sink->Release(rejected ? LogLevel::Warning : LogLevel::Info);
class ROCKS_CONSOLEUI_API ConsoleLogSink final : public config::ConsoleSink {
public:
    explicit ConsoleLogSink(Allocator& allocator) noexcept : held_(allocator) {
    }

    void Hold() noexcept {
        holding_ = true;
    }

    // 모은 글을 level로 남기고 모으기를 끝낸다.
    void Release(LogLevel level) noexcept;

    Result<void> Write(StringView text) noexcept override;

private:
    static void WriteLines(StringView text, LogLevel level) noexcept;

    String held_;
    bool holding_ = false;
};

} // namespace rocks::ui
