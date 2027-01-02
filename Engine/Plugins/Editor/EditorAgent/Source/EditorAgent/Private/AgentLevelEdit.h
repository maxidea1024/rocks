#pragma once

#include "AgentChanges.h"
#include "AgentLevelChange.h"
#include "AgentObjectIds.h"
#include "AgentReferences.h"

#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

class AgentValueReader;
class AgentValueWriter;

// 에이전트가 레벨을 어디까지 봤는지다. 그 뒤에 남이 고친 필드에는 쓰지 않는다.
struct AgentLevelView {
    const AgentChanges* changes = nullptr;
    uint64 cursor = 0;
    uint64 reader = 0;
};

// `edit` 도구다(Docs/Design/EditorAgent). 여러 고치기를 undo 하나로 묶어 차례로 한다. 하나라도
// 실패하면 모두 되돌리고 어느 것이 왜 실패했는지 쓴다.
//
// 사용 예:
//   AgentLevelEdit edit(allocator, levels, ids, index, view);
//   AgentLevelEditRecord record(allocator);
//   const bool done = edit.Run(arguments, record, out);
//
// 게임 스레드 전용이다. 레벨이 열려 있어야 하고 부르기 전에 문서가 Remote 명령을 받게 한다.
class AgentLevelEdit final {
public:
    AgentLevelEdit(Allocator& allocator, EditorLevelSession& levels, AgentObjectIds& ids,
                   const AssetIndex* assets, const AgentLevelView& view = {}) noexcept;

    // 성공하면 record에 거래 번호와 바뀐 것을 적는다. 실패하면 record는 비어 있다.
    bool Run(JsonValue arguments, AgentLevelEditRecord& record, StringBuilderBase& out) noexcept;

private:
    struct Operation {
        JsonValue json;
        AgentValueWriter& writer;
        AgentValueReader& reader;
        AgentLevelEditRecord& record;
        StringBuilderBase& out; // 만든 객체를 알리는 줄
        StringBuilderBase& why;
    };

    bool RunOne(const Operation& operation) noexcept;
    bool Set(const Operation& operation, ObjectHandle object) noexcept;
    bool Spawn(const Operation& operation) noexcept;
    bool AddComponent(const Operation& operation) noexcept;
    // 더할 컴포넌트를 붙일 컴포넌트다. 적지 않았거나 null이거나 actor 자신이면 비운다(루트에
    // 붙는다). 다른 Actor의 것이거나 자리가 없는 것이면 까닭을 쓰고 거짓이다.
    bool FindAddParent(const Operation& operation, ObjectHandle actor,
                       ObjectHandle& parent) noexcept;
    bool IsSceneComponent(ObjectHandle object) noexcept;
    bool Delete(const Operation& operation) noexcept;
    bool Attach(const Operation& operation, ObjectHandle child, JsonValue parent,
                bool keepWorld) noexcept;
    bool WriteValue(const Operation& operation, ObjectHandle object, StringView path,
                    JsonValue value) noexcept;
    // path에 있는 값을 사람이 읽을 한 줄로 쓴다. 읽지 못하면 비운다.
    bool ReadShown(const Operation& operation, ObjectHandle object, StringView path,
                   String& out) noexcept;
    // 바꾼 것을 적는다. 자리를 얻지 못하면 수만 센다.
    AgentLevelChange* Note(const Operation& operation, AgentLevelChangeKind kind,
                           ObjectHandle object) noexcept;
    void NoteValue(const Operation& operation, ObjectHandle object, StringView path,
                   String&& before) noexcept;
    bool SetSpawnedLabel(const Operation& operation, ObjectHandle actor, StringView base) noexcept;
    // 쓰려는 필드를 가진 객체다: object 자신, 아니면 루트, 아니면 그 필드를 가진 첫 component다.
    ObjectHandle OwnerOf(AgentValueWriter& writer, ObjectHandle object, StringView path) noexcept;
    ObjectHandle RootOf(ObjectHandle object) noexcept;
    // 번호·별명 인자를 객체로 바꾼다. 없으면 까닭을 쓰고 빈 handle이다.
    ObjectHandle ObjectOf(const Operation& operation, JsonValue id) noexcept;
    bool FindType(const Operation& operation, TypeId base, TypeId& type) noexcept;
    bool Succeeded(const Operation& operation, const CommandResult& result) noexcept;

    Allocator& allocator_;
    EditorLevelSession& levels_;
    World& world_;
    AgentObjectIds& ids_;
    AgentReferences references_;
    CommandHeader header_{};
    AgentLevelView view_;
    // 이 호출이 만든 객체다. 만든 뒤의 값 쓰기는 따로 적지 않는다.
    Array<ObjectHandle> made_;
};

} // namespace rocks::editor
