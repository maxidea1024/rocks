#pragma once

#include "AgentObjectIds.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks::editor {

class AgentChatDisk;

// 객체 번호를 프로젝트의 대화 폴더에
// 남긴다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.8.1절). 다시 켠 뒤에도 옛 대화의 `#12`와
// 링크가 같은 Actor를 가리킨다.
//
// 한 프로젝트를 여러 에디터가 열 수 있으므로 에디터마다 자리 하나를 잠그고 그 자리의 번호만 준다.
// 다른 자리의 파일은 읽기만 한다.
//
// 사용 예:
//   AgentObjectIdStore store(allocator, disk, ids);
//   store.Open(chats.ProjectFolder());
//   store.Update(now);   // 프레임마다
//
// 게임 스레드 전용이다. 쓰기는 AgentChatDisk의 스레드가 한다.
class AgentObjectIdStore final {
public:
    // 자리마다 쓰는 번호의 수다.
    static constexpr uint32 IdsPerSeat = 100'000'000;
    static constexpr usize SeatCount = 4;

    AgentObjectIdStore(Allocator& allocator, AgentChatDisk& disk, AgentObjectIds& ids) noexcept;
    // 저장하고 자리를 놓는다.
    ~AgentObjectIdStore() noexcept;
    AgentObjectIdStore(const AgentObjectIdStore&) = delete;
    AgentObjectIdStore& operator=(const AgentObjectIdStore&) = delete;

    // 앞 프로젝트를 저장하고 folder의 번호를 읽는다. ids는 처음부터 다시 센다. folder가 비었거나
    // 자리가 없으면 이번 실행에만 남는 번호를 준다.
    void Open(StringView folder) noexcept;
    // 새 번호가 있으면 저장한다. now는 커지기만 하는 ms다.
    void Update(uint64 now) noexcept;
    // 기다리지 않고 저장한다.
    void Save() noexcept;

    // 저장할 것이 남아 Update를 더 불러야 하는지다.
    bool NeedsUpdate() const noexcept;

private:
    using Named = AgentObjectIds::Named;

    struct Saved {
        explicit Saved(Allocator& allocator) noexcept : names(allocator) {
        }

        uint32 next = 0;
        Array<Named> names;
    };

    void Close() noexcept;
    bool TakeSeat(usize seat) noexcept;
    Result<void> PathOf(usize seat, StringView extension, String& out) const noexcept;
    // 파일이 없으면 빈 표다. 깨졌거나 더 새 판이면 CorruptData다.
    Result<void> Read(usize seat, Saved& out) noexcept;
    // next는 다음 실행이 처음 줄 번호다.
    void Write(uint32 next) noexcept;

    Allocator& allocator_;
    AgentChatDisk& disk_;
    AgentObjectIds& ids_;
    String folder_;
    platform::FileLock lock_;
    usize seat_ = SeatCount; // SeatCount면 자리가 없다
    uint32 savedNext_ = 0;
    usize savedNames_ = 0;
    uint64 savedAt_ = 0;
};

} // namespace rocks::editor
