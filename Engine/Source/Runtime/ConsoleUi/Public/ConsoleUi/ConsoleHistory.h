#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 기억하는 콘솔 줄 수다(UE FConsoleHistory — ConsoleManager.cpp 3518행 64).
inline constexpr usize MaxConsoleHistoryLines = 64;
// 이력 파일 형식 버전·이름·읽는 최대 크기다(크기를 넘으면 읽지 못한 파일이다).
inline constexpr int64 ConsoleHistoryVersion = 1;
inline constexpr StringView ConsoleHistoryFileName = "ConsoleHistory.json";
// 형식이 틀린 이력 파일을 다음 저장 때 옮겨 두는 이름이다.
inline constexpr StringView ConsoleHistoryRejectedFileName = "ConsoleHistory.rejected.json";
inline constexpr uint64 MaxConsoleHistoryFileBytes = 1024 * 1024;

// 콘솔 입력 이력이다(Docs/Design/RocksStrata 44.4.3 2 — UE FConsoleHistory). 최근 것이 끝이고, 같은
// 줄을 다시 넣으면 끝으로 옮기며, MaxConsoleHistoryLines를 넘으면 앞의 것을 버린다. 파일 형식은
// `{ "version": 1, "lines": ["...", ...] }`이다. UI가 없는 순수 데이터다.
//
// 사용 예:
//   ConsoleHistory history(allocator);
//   (void)history.Load(userDirectory);      // 부르지 않으면 이번 실행에서만 기억한다
//   if (auto added = history.Add("render.graph.immediate"); added) { (void)history.Save(); }
//
// 수명: allocator는 이 객체보다 오래 산다. 한 스레드(UI 스레드)에서만 쓴다.
class ROCKS_CONSOLEUI_API ConsoleHistory {
public:
    explicit ConsoleHistory(Allocator& allocator) noexcept;

    ConsoleHistory(const ConsoleHistory&) = delete;
    ConsoleHistory& operator=(const ConsoleHistory&) = delete;

    // directory의 ConsoleHistory.json을 읽어 이력을 바꾼다. 파일이 없으면 빈 이력이다. 형식이
    // 틀리면(손상, 더 새 version) Warning과 함께 빈 이력으로 시작하고, 다음 Save가 원본을
    // ConsoleHistory.rejected.json으로 남긴 뒤 쓴다. 읽지 못한 파일은 Warning과 함께 빈 이력이고
    // 덮어쓰지 않는다. 문자열이 아니거나 빈 줄은 뺀다. 오류: 빈 directory InvalidArgument, 할당
    // 실패(이때도 저장하지 않는다 — CanSave 거짓).
    Result<void> Load(StringView directory) noexcept;

    // line을 끝에 넣는다(앞뒤 공백을 뺀다). 오류: 빈 줄 InvalidArgument, 할당 실패(이력은 그대로).
    Result<void> Add(StringView line) noexcept;

    // Load한 폴더에 원자적으로 쓴다. 오류: Load 전이면 NotReady, 읽지 못한 파일이면 Unsupported,
    // 쓰기·할당 오류.
    Result<void> Save() noexcept;

    // 저장할 수 있는지다(Load했고 그 파일을 읽지 못한 것이 아니다).
    bool CanSave() const noexcept {
        return !directory_.IsEmpty() && !unreadable_;
    }

    Span<const String> Lines() const noexcept {
        return lines_.View();
    }

private:
    Result<void> Read() noexcept;
    // text가 이력 문서가 아니면 rejected를 참으로 둔다.
    Result<void> Parse(StringView text, bool& rejected) noexcept;
    Result<void> KeepRejected() noexcept;

    Allocator& allocator_;
    Array<String> lines_;
    String directory_;
    // 거부한 파일의 내용이다(다음 Save가 옮겨 둔다).
    Array<uint8> rejected_;
    bool hasRejected_ = false;
    bool unreadable_ = false;
};

} // namespace rocks::ui
