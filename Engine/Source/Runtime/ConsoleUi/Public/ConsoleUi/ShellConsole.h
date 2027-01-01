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

// 셸 콘솔이다(Docs/Design/RocksStrata 44.4.3 2 — UE FConsoleCommandExecutor "Cmd"와
// FConsoleHistory). 상태 표시줄 콘솔 입력(창마다)과 독 탭 Output Log의 입력 줄이 하나를 함께 쓴다.
// 줄은 Tryout이 돌면 그 세션의 설정 문맥, 아니면 셸 문맥이 처리한다. 입력한 줄(`Cmd: <줄>`)과
// 출력은 Output Log의 Console 분류로 남는다.
//
// 사용 예:
//   ShellConsole console(allocator, args.settings,
//                        ShellConsole::TryoutSettings::CreateLambda([&tryout]() noexcept {
//                            return tryout.TryoutSettings();
//                        }));
//   console.Execute("render.graph.immediate true");
//
// 수명: allocator·settings·tryout이 가리키는 것은 이 객체보다 오래 산다. 입력 줄은 이 객체보다 먼저
// 사라진다. 설정 문맥의 소유 스레드(UI 스레드) 전용이다.
class ROCKS_CONSOLEUI_API ShellConsole {
public:
    using TryoutSettings = Delegate<config::ConfigContext*()>;

    // settings가 null이면(시험 호스트) 콘솔이 없다(IsAvailable 거짓).
    ShellConsole(Allocator& allocator, config::ConfigContext* settings,
                 TryoutSettings tryout) noexcept;

    ShellConsole(const ShellConsole&) = delete;
    ShellConsole& operator=(const ShellConsole&) = delete;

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
    TryoutSettings tryout_;
    ConsoleHistory history_;
    // 큐에 든 명령이 다음 Sync까지 쥐므로 공유 소유다. 처음 실행할 때 만든다.
    SharedPtr<ConsoleLogSink> sink_;
    bool saveFailureReported_ = false;
};

} // namespace rocks::ui
