#pragma once

#include <ConsoleUi/ConsoleHistory.h>
#include <ConsoleUi/ConsoleLogSink.h>

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

// 한 번에 보이는 제안 수의 상한이다(행을 모두 만들므로 이름 수천 개를 한꺼번에 펼치지 않는다).
inline constexpr usize MaxConsoleSuggestions = 100;

// 콘솔 한 줄을 실행하고 이력과 제안을 주는 실행기다(Docs/Design/GameConsole.ko.md 2장, 에디터는
// Docs/Design/RocksStrata 44.4.3 2 — UE FConsoleCommandExecutor "Cmd"와 FConsoleHistory). 입력 줄이
// 여럿이어도(에디터의 상태 표시줄과 Output Log) 하나를 함께 쓴다. 줄은 active가 주는 설정 문맥이
// 처리하고, active가 비었거나 null을 주면 settings가 처리한다. 에디터는 Tryout이 도는 동안 그
// 세션의 문맥을 준다. 입력한 줄(`Cmd: <줄>`)과 출력은 로그의 Console 분류로 남는다.
//
// 사용 예:
//   ConsoleSession console(allocator, &config, {});
//   console.EnableHistoryFile(userDirectory);
//   console.Execute("render.graph.immediate true");
//
// 수명: allocator·settings와 active가 가리키는 것은 이 객체보다 오래 산다. 입력 줄은 이 객체보다
// 먼저 사라진다. 설정 문맥의 소유 스레드 전용이다.
class ROCKS_CONSOLEUI_API ConsoleSession {
public:
    // 지금 줄을 받을 설정 문맥을 준다(null이면 settings).
    using ActiveSettings = Delegate<config::ConfigContext*()>;

    // settings가 null이면(시험 호스트) 콘솔이 없다(IsAvailable 거짓).
    ConsoleSession(Allocator& allocator, config::ConfigContext* settings,
                   ActiveSettings active) noexcept;

    ConsoleSession(const ConsoleSession&) = delete;
    ConsoleSession& operator=(const ConsoleSession&) = delete;

    bool IsAvailable() const noexcept {
        return settings_ != nullptr;
    }

    // 이력을 directory의 파일에서 읽고 그 뒤 바뀔 때마다 저장한다. 실패하면 Warning 뒤 이번
    // 실행에서만 기억한다.
    void EnableHistoryFile(StringView directory) noexcept;

    // line 한 줄을 실행한다(빈 줄은 무시한다). 이력에 넣고 결과를 로그로 남긴다. 거부·모르는 이름은
    // Warning이다.
    void Execute(StringView line) noexcept;

    // 글자가 이름에 든 콘솔 설정·명령을 out에 더한다(SuggestionTextBox::SuggestionFactory). 이름
    // 뒤에 값을 쓰기 시작했으면(공백) 제안하지 않는다. MaxConsoleSuggestions까지다.
    void Suggest(StringView text, Array<String>& out) noexcept;
    // 이력을 오래된 것부터 out에 더한다(SuggestionTextBox::HistoryFactory).
    void ListHistory(Array<String>& out) const noexcept;

    const ConsoleHistory& History() const noexcept {
        return history_;
    }

private:
    config::ConfigContext* Context() noexcept;
    void Remember(StringView line) noexcept;

    Allocator& allocator_;
    config::ConfigContext* settings_;
    ActiveSettings active_;
    ConsoleHistory history_;
    // 큐에 든 명령이 다음 Sync까지 쥐므로 공유 소유다. 처음 실행할 때 만든다.
    SharedPtr<ConsoleLogSink> sink_;
    bool saveFailureReported_ = false;
};

} // namespace rocks::ui
