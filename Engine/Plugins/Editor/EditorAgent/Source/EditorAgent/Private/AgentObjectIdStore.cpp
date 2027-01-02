#include "AgentObjectIdStore.h"

#include "AgentChatDisk.h"
#include "AgentChatJson.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr uint64 FileVersion = 1;
constexpr uint64 MaxFileBytes = uint64{1} << 20;
// 파일에 남기는 Actor의 수다. 넘으면 오래된 번호부터 잊는다.
constexpr usize MaxNames = 5000;
// 저장한 뒤 이만큼은 더 줘도 다시 저장하지 않는다. 갑자기 꺼져도 다음 실행은 이 뒤부터 준다.
constexpr uint32 SpareIds = 1000;
constexpr uint64 SaveMilliseconds = 2000;

constexpr uint32 FirstIdOf(usize seat) noexcept {
    return static_cast<uint32>(seat) * AgentObjectIdStore::IdsPerSeat + 1;
}

} // namespace

AgentObjectIdStore::AgentObjectIdStore(Allocator& allocator, AgentChatDisk& disk,
                                       AgentObjectIds& ids) noexcept
    : allocator_(allocator), disk_(disk), ids_(ids), folder_(allocator) {
}

AgentObjectIdStore::~AgentObjectIdStore() noexcept {
    Close();
}

Result<void> AgentObjectIdStore::PathOf(usize seat, StringView extension,
                                        String& out) const noexcept {
    StringBuilder<512> path(allocator_);
    path.Append(folder_.View()).Append("/objects");
    if (seat > 0) {
        path.AppendFormat("-{}", seat + 1);
    }

    path.Append(extension);
    return path.HasFailed() ? path.Status() : out.TryAssign(path.View());
}

bool AgentObjectIdStore::TakeSeat(usize seat) noexcept {
    String path(allocator_);
    return PathOf(seat, ".lock", path) &&
           platform::MakeDirectoryTree(disk_.Files(), folder_.View().Data(),
                                       folder_.View().ByteCount()) &&
           lock_.Acquire(path.View().Data(), path.View().ByteCount(), 0);
}

Result<void> AgentObjectIdStore::Read(usize seat, Saved& out) noexcept {
    const uint32 first = FirstIdOf(seat);
    out.next = first;
    String path(allocator_);
    Array<uint8> bytes(allocator_);
    bool existed = false;
    Result<void> read = PathOf(seat, ".json", path);
    if (read) {
        read = ReadWholeFile(disk_.Files(), path.View(), MaxFileBytes, bytes, existed);
    }

    if (!read || !existed) {
        return read;
    }

    JsonDocument document(allocator_);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue root = parsed.Succeeded() ? document.Root() : JsonValue();
    const uint64 next = root.IsObject() ? AgentChatCountOf(root.Find("next")) : 0;
    if (next < first || next - first >= IdsPerSeat ||
        AgentChatCountOf(root.Find("version")) != FileVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.next = static_cast<uint32>(next);
    const JsonValue actors = root.Find("actors");
    for (usize index = 0; actors.IsObject() && index < actors.Size(); ++index) {
        const auto id = TryParseUInt32(actors.KeyAt(index));
        const auto entity = TryParseGuid(AgentChatTextOf(actors.ValueAt(index)));
        // 줄 번호와 겹치는 것은 믿지 않는다.
        if (!id || !entity || id.Value() < first || id.Value() >= out.next) {
            continue;
        }

        if (auto kept = out.names.TryPushBack(Named{id.Value(), entity.Value()}); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

void AgentObjectIdStore::Open(StringView folder) noexcept {
    Close();
    ids_.Reset(FirstIdOf(0));
    if (folder.IsEmpty() || !folder_.TryAssign(folder)) {
        return;
    }

    Saved mine(allocator_);
    for (usize seat = 0; seat < SeatCount; ++seat) {
        // 자리를 잡은 뒤에 읽는다. 앞 주인이 쓰던 것일 수 있다.
        const bool taken = seat_ == SeatCount && TakeSeat(seat);
        Saved saved(allocator_);
        if (auto read = Read(seat, saved); !read) {
            Log::Warning(LogEditorAgent, "The object numbers {Seat} could not be read ({Error})",
                         seat + 1, ErrorCodeName(read.Error()));
            // 어디까지 줬는지 모르므로 이 자리의 번호는 쓰지 않는다.
            if (taken) {
                lock_.Release();
            }

            continue;
        }

        if (taken) {
            seat_ = seat;
            mine = Move(saved);
            continue;
        }

        for (const Named& name : saved.names) {
            ids_.Restore(name, false);
        }
    }

    if (seat_ == SeatCount) {
        Log::Warning(LogEditorAgent, "The object numbers of this editor are not saved");
        ids_.SetNext(FirstIdOf(SeatCount));
        return;
    }

    // 앞의 Restore는 다음 번호를 바꾸지 않는다.
    ids_.SetNext(mine.next);
    for (const Named& name : mine.names) {
        ids_.Restore(name, true);
    }

    savedNext_ = mine.next;
    savedNames_ = ids_.Names().Size();
}

void AgentObjectIdStore::Close() noexcept {
    if (seat_ < SeatCount) {
        // 끝까지 저장한 뒤에 자리를 놓아야 다음 주인이 다 읽는다.
        if (ids_.Next() != savedNext_ || ids_.Names().Size() != savedNames_) {
            Write(ids_.Next());
        }

        disk_.Flush();
        lock_.Release();
        seat_ = SeatCount;
    }

    folder_.Clear();
}

bool AgentObjectIdStore::NeedsUpdate() const noexcept {
    return seat_ < SeatCount && (ids_.Next() > savedNext_ || ids_.Names().Size() != savedNames_);
}

void AgentObjectIdStore::Update(uint64 now) noexcept {
    // 번호가 저장한 끝을 넘었으면 기다리지 않는다. 다시 줄 수 있기 때문이다.
    if (NeedsUpdate() && (ids_.Next() > savedNext_ || now - savedAt_ >= SaveMilliseconds)) {
        savedAt_ = now;
        Save();
    }
}

void AgentObjectIdStore::Save() noexcept {
    if (NeedsUpdate()) {
        Write(ids_.Next() + SpareIds);
    }
}

void AgentObjectIdStore::Write(uint32 next) noexcept {
    const Span<const Named> names = ids_.Names();
    StringBuilder<4096> text(allocator_);
    JsonWriter json(text);
    static_cast<void>(json.BeginObject());
    AgentChatPutCount(json, "version", FileVersion);
    AgentChatPutCount(json, "next", next);
    AgentChatOpenObject(json, "actors");
    for (usize index = names.Size() - math::Min(names.Size(), MaxNames); index < names.Size();
         ++index) {
        StringBuilder<16> id(allocator_);
        StringBuilder<64> entity(allocator_);
        id.AppendFormat("{}", names[index].id);
        entity.AppendFormat("{}", names[index].entity);
        AgentChatPut(json, id.View(), entity.View());
    }

    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    String path(allocator_);
    if (json.Finish() && PathOf(seat_, ".json", path)) {
        disk_.Replace(path.View(), text.View());
    }

    // 쓰지 못한 것은 AgentChatDisk가 알린다. 프레임마다 되풀이하지 않는다.
    savedNext_ = next;
    savedNames_ = names.Size();
}

} // namespace rocks::editor
