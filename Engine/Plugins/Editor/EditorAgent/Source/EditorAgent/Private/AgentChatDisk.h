#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::editor {

// 파일에 쓰는 일을 전용 스레드가 순서대로 한다. 게임 스레드는 큐에 넣기만 하므로 디스크가 느려도
// 멈추지 않는다. 없는 폴더는 만든다.
//
// 사용 예:
//   AgentChatDisk disk(allocator, platform::PhysicalFileSystem());
//   disk.Append("C:/Data/Chat/log.jsonl", "{\"turn\":{}}\n");
//   disk.Flush();   // 끝날 때까지 기다린다(닫을 때와 시험에서만)
//   if (ErrorCode error; disk.TakeFailure(error)) { ... }
//
// 스레드: 공개 함수는 소유 스레드에서만 부른다.
class AgentChatDisk final {
public:
    AgentChatDisk(Allocator& allocator, platform::FileSystem& files) noexcept;
    // 남은 일을 끝내고 돌아온다.
    ~AgentChatDisk() noexcept;
    AgentChatDisk(const AgentChatDisk&) = delete;
    AgentChatDisk& operator=(const AgentChatDisk&) = delete;

    platform::FileSystem& Files() const noexcept {
        return files_;
    }

    // 파일 끝에 붙인다. 없으면 만든다.
    void Append(StringView path, StringView text) noexcept;
    // 파일을 통째로 바꾼다. 도중에 전원이 끊겨도 앞 내용이나 새 내용 가운데 하나다. IsDone에 물을
    // 번호를 주고, 맡기지 못했으면 0이다.
    uint64 Replace(StringView path, StringView text) noexcept;
    uint64 Replace(StringView path, Span<const uint8> bytes) noexcept;
    // 그 번호의 일이 끝났는지다. 실패해도 끝난 것이므로 파일을 보아야 한다.
    bool IsDone(uint64 ticket) noexcept;
    // 폴더를 안의 것까지 지운다.
    void RemoveFolder(StringView path) noexcept;
    // 넣은 일이 모두 끝날 때까지 기다린다.
    void Flush() noexcept;
    // 지난번에 물은 뒤 실패한 일이 있으면 참이고 그 첫 오류를 준다.
    bool TakeFailure(ErrorCode& error) noexcept;

private:
    enum class Work : uint8 {
        Append,
        Replace,
        RemoveFolder
    };

    struct Job {
        explicit Job(Allocator& allocator) noexcept : path(allocator), bytes(allocator) {
        }

        Work work = Work::Append;
        uint64 ticket = 0;
        String path;
        // 그림도 담으므로 글(UTF-8)이 아닐 수 있다.
        Array<uint8> bytes;
    };

    static void WorkThread(void* disk) noexcept;
    void Run() noexcept;
    Result<void> Do(const Job& job) noexcept;
    Result<void> DoAppend(const Job& job) noexcept;
    uint64 Put(Work work, StringView path, Span<const uint8> bytes) noexcept;
    void Fail(ErrorCode error) noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    platform::Thread thread_;
    platform::Mutex mutex_;
    platform::ConditionVariable changed_; // jobs_, busy_, stopping_이 바뀌었다
    Array<Job> jobs_;
    // 일은 맡긴 차례대로 끝나므로 마지막으로 끝난 번호 하나면 된다.
    uint64 lastTicket_ = 0;
    uint64 doneTicket_ = 0;
    bool busy_ = false;
    bool stopping_ = false;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks::editor
