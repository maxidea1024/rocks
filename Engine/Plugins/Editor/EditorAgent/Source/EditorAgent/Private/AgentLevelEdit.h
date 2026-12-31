#pragma once

#include "AgentObjectIds.h"
#include "AgentReferences.h"

#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

class AgentValueWriter;

// `edit` 도구다(Docs/Design/EditorAgent). 여러 고치기를 undo 하나로 묶어 차례로 한다. 하나라도
// 실패하면 모두 되돌리고 어느 것이 왜 실패했는지 쓴다.
//
// 사용 예:
//   AgentLevelEdit edit(allocator, levels, ids, index);
//   const bool done = edit.Run(arguments, out);
//
// 게임 스레드 전용이다. 레벨이 열려 있어야 하고 부르기 전에 문서가 Remote 명령을 받게 한다.
class AgentLevelEdit final {
public:
    AgentLevelEdit(Allocator& allocator, EditorLevelSession& levels, AgentObjectIds& ids,
                   const AssetIndex* assets) noexcept;

    bool Run(JsonValue arguments, StringBuilderBase& out) noexcept;

private:
    struct Operation {
        JsonValue json;
        AgentValueWriter& writer;
        StringBuilderBase& out; // 만든 객체를 알리는 줄
        StringBuilderBase& why;
    };

    bool RunOne(const Operation& operation) noexcept;
    bool Set(const Operation& operation, ObjectHandle object) noexcept;
    bool Spawn(const Operation& operation) noexcept;
    bool AddComponent(const Operation& operation) noexcept;
    // 더한 컴포넌트를 parent(없으면 actor의 루트)에 붙인다(인스펙터의 Add와 같다).
    bool AttachAdded(const Operation& operation, ObjectHandle actor,
                     ObjectHandle component) noexcept;
    // 더한 컴포넌트에 label이나 타입 이름으로 겹치지 않는 이름을 준다.
    bool SetAddedLabel(const Operation& operation, ObjectHandle actor,
                       ObjectHandle component) noexcept;
    bool Delete(const Operation& operation) noexcept;
    bool Attach(const Operation& operation, ObjectHandle child, JsonValue parent,
                bool keepWorld) noexcept;
    bool WriteValue(const Operation& operation, ObjectHandle object, StringView path,
                    JsonValue value) noexcept;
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
};

} // namespace rocks::editor
