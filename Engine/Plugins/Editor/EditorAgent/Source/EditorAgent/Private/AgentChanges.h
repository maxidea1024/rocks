#pragma once

#include "AgentObjectIds.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditObjects.h>
#include <World/World.h>

namespace rocks::editor {

// 바꾼 쪽이다. 0은 에디터 사용자이고 그 밖은 에이전트 연결 번호다.
inline constexpr uint64 AgentChangeByUser = 0;

// 레벨에서 바뀐 것의 짧은 기록이다(Docs/Design/EditorAgent). 에이전트가 "그 뒤로 무엇이 바뀌었나"를
// 순번 하나로 묻고 바뀐 것만 받는다. 값 편집은 편집 관찰자로 듣고, 생기고 사라진 Actor는 앞서 본
// 목록과 비교해 찾는다(undo가 되살린 것도 이 길로 잡힌다).
//
// 사용 예:
//   changes.Attach(world);
//   changes.Sync(document.Revision());          // 그동안 사용자가 한 일
//   changes.SetSource(connection);
//   ... 명령 실행 ...
//   changes.Sync(document.Revision());
//   changes.SetSource(AgentChangeByUser);
//   changes.WriteSince(cursor, connection, out);
//
// 게임 스레드 전용이다. Detach 전에 World를 부수지 않는다.
class AgentChanges final : private EditObserver {
public:
    // 기억하는 기록 수다. 이보다 오래된 순번을 물으면 처음부터 다시 읽으라고 답한다.
    static constexpr usize Capacity = 512;

    AgentChanges(Allocator& allocator, AgentObjectIds& ids) noexcept;
    ~AgentChanges() noexcept;
    AgentChanges(const AgentChanges&) = delete;
    AgentChanges& operator=(const AgentChanges&) = delete;

    // world를 듣기 시작하고 지금 Actor 목록을 기준으로 삼는다.
    void Attach(World& world) noexcept;
    // 듣기를 그치고 모두 잊는다. 순번은 이어서 센다.
    void Detach() noexcept;

    // Actor 목록을 다시 훑어 생기고 사라진 것을 적는다. revision이 앞과 같으면 훑지 않는다.
    void Sync(uint64 revision) noexcept;
    // 이 뒤의 기록을 만든 쪽이다.
    void SetSource(uint64 source) noexcept {
        source_ = source;
    }

    // 마지막 기록의 순번이다. 다음에 물을 자리로 준다.
    uint64 Cursor() const noexcept {
        return next_ - 1;
    }

    // cursor 뒤의 기록을 모두 들고 있는지다. 거짓이면 전체 상태를 다시 읽어야 한다.
    bool Covers(uint64 cursor) const noexcept;
    // cursor 뒤에 reader가 아닌 쪽이 바꾼 것을 한 줄에 하나씩 쓴다. 쓴 줄 수를 돌려준다.
    usize WriteSince(uint64 cursor, uint64 reader, StringBuilderBase& out) const noexcept;
    // cursor 뒤에 reader가 아닌 쪽이 object의 path를 고쳤는지다. 되돌리기는 그 객체의 모든 필드를
    // 고친 것으로 본다.
    bool IsEditedSince(uint64 cursor, uint64 reader, ObjectHandle object,
                       StringView path) const noexcept;

private:
    enum class Kind : uint8 {
        Added,
        Removed,
        Edited
    };

    struct Change {
        explicit Change(Allocator& allocator) noexcept : text(allocator) {
        }

        uint64 sequence = 0;
        uint64 source = AgentChangeByUser;
        Kind kind = Kind::Edited;
        uint32 actor = 0;
        uint32 part = 0; // 고친 객체가 Actor가 아니면 그 번호다
        String text;     // 이름:타입 또는 필드 경로
    };

    struct KnownActor {
        explicit KnownActor(Allocator& allocator) noexcept : text(allocator) {
        }

        String text;
        uint64 seen = 0;
    };

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

    void AddEdit(ObjectHandle object, StringView text) noexcept;
    void Add(Kind kind, uint32 actor, uint32 part, StringView text) noexcept;
    // 기록을 만들지 못했다. 지금까지의 순번을 모두 무효로 해 전체를 다시 읽게 한다.
    void Lose() noexcept;

    Allocator& allocator_;
    AgentObjectIds& ids_;
    World* world_ = nullptr;
    Array<Change> changes_;
    HashMap<uint32, KnownActor> known_;
    uint64 next_ = 1;
    uint64 oldest_ = 1; // 이 순번부터 빠짐없이 들고 있다
    uint64 pass_ = 0;
    uint64 revision_ = 0;
    uint64 source_ = AgentChangeByUser;
};

} // namespace rocks::editor
