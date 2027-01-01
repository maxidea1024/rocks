#pragma once

#include "AgentChatArchive.h"
#include "AgentChatDisk.h"
#include "AgentChatRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks::editor {

// 프로젝트 하나의 대화들을 두는 폴더다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.8절).
//
//   <사용자 데이터>/Rocks/Assistant/options.json
//   <사용자 데이터>/Rocks/Assistant/<프로젝트>/<대화>/{chat.json, log.jsonl,
//       waiting.json, images/, lock}
//
// 읽기는 바로 하고 쓰기는 AgentChatDisk의 스레드가 한다. 읽기 전에 그 쓰기가 끝나 있어야 하므로
// 같은 실행에서 쓴 것은 그림만 다시 읽는다(IsPictureSaved가 참인 뒤).
//
// 게임 스레드 전용이다. 열지 못했으면 모든 쓰기는 아무 일도 하지 않고 대화는 이번 실행에만 남는다.
class AgentChatStore final {
public:
    AgentChatStore(Allocator& allocator, AgentChatDisk& disk) noexcept;
    AgentChatStore(const AgentChatStore&) = delete;
    AgentChatStore& operator=(const AgentChatStore&) = delete;

    // root는 Assistant 폴더, project는 프로젝트의 절대 경로다. 만들지는 않는다. 오류는 할당 오류다.
    Result<void> Open(StringView root, StringView project) noexcept;

    // 열지 않은 것으로 돌아간다. 맡긴 쓰기는 마저 한다.
    void Close() noexcept {
        project_.Clear();
    }

    bool IsOpen() const noexcept {
        return !project_.IsEmpty();
    }

    // 이 프로젝트의 폴더다. 열지 않았으면 비어 있다.
    StringView ProjectFolder() const noexcept {
        return project_.View();
    }

    // 이 프로젝트의 대화를 모두 읽는다. 읽지 못한 대화는 로그를 남기고 건너뛴다.
    Result<void> List(Array<AgentChatRecord>& out) noexcept;
    // record.id의 chat.json을 다시 읽는다. 없으면 NotFound, 깨졌으면 CorruptData이고 record는
    // 그대로다.
    Result<void> Read(AgentChatRecord& record) noexcept;
    // 그림은 읽지 않는다(ReadPicture). 기록이 없으면 NotFound다.
    Result<void> ReadLog(const AgentChatRecord& record, AgentChatLog& out) noexcept;
    // 대화를 이 에디터가 맡는다. 다른 에디터가 맡고 있으면 Busy다.
    Result<void> Lock(const AgentChatRecord& record, platform::FileLock& lock) noexcept;

    void SaveRecord(const AgentChatRecord& record) noexcept;
    // 지금까지 맡긴 쓰기가 끝날 때까지 기다린다.
    void Flush() noexcept;
    void AppendLog(const AgentChatRecord& record, StringView lines) noexcept;
    // 보내지 못하고 남은 말이다. 없으면 비어 있다.
    Result<void> ReadWaiting(const AgentChatRecord& record, Array<AgentChatWaiting>& out) noexcept;
    void SaveWaiting(const AgentChatRecord& record, Span<const AgentChatWaiting> waiting) noexcept;
    // entry 항목의 index번째 그림을 적는다. IsPictureSaved에 물을 번호를 주고, 적지 않으면 0이다.
    uint64 SavePicture(const AgentChatRecord& record, uint64 entry, usize index,
                       Span<const uint8> png) noexcept;
    // 맡긴 쓰기가 아직이면 비어 있다. 끝났으면 파일이 그 크기로 있는지다.
    Optional<bool> IsPictureSaved(const AgentChatRecord& record, uint64 entry, usize index,
                                  uint64 ticket, usize byteCount) noexcept;
    // 그림을 빈 out에 읽는다. 없으면 NotFound다.
    Result<void> ReadPicture(const AgentChatRecord& record, uint64 entry, usize index,
                             Array<uint8>& out) noexcept;
    void Remove(const AgentChatRecord& record) noexcept;

    Result<void> ReadOptions(Array<AgentChatKnownOptions>& out) noexcept;
    void SaveOptions(Span<const AgentChatKnownOptions> agents) noexcept;

private:
    // 대화 폴더 안의 경로를 만든다. file이 비면 폴더다.
    Result<void> PathOf(const AgentChatRecord& record, StringView file, String& out) const noexcept;
    Result<void> PictureOf(const AgentChatRecord& record, uint64 entry, usize index,
                           String& out) const noexcept;
    Result<void> ReadText(StringView path, uint64 limit, Array<uint8>& out) noexcept;

    Allocator& allocator_;
    AgentChatDisk& disk_;
    String root_;
    // 이 프로젝트의 폴더다. 비면 열지 않았다.
    String project_;
};

} // namespace rocks::editor
