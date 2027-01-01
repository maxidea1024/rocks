#pragma once

#include "AgentReferences.h"

#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <Object/PropertyPath.h>
#include <ReflectionText/TextValue.h>
#include <World/World.h>

namespace rocks::editor {

// 에이전트가 준 JSON 값을 편집 명령으로 쓴다. AgentValueReader가 보이는 꼴을 그대로 받는다: 벡터는
// `[x,y,z]`, 회전은 `[pitch,yaw,roll]`(도), 레벨 객체는 `"#12"`, 에셋은 `"/Game/..."`, struct는
// 바꿀 멤버만 든 객체다. Optional은 담긴 값의 꼴이고 `null`이면 끈다. Inspector와 같은 명령을
// 거치므로 고칠 수 없는 필드는 같은 까닭으로 거부된다.
//
// 사용 예(부르는 쪽이 연 Transaction 안에서):
//   AgentValueWriter writer(allocator, world, references, commands, header);
//   if (!writer.Write(component, "relativeTransform.translation", value, why)) { ... }
//
// 게임 스레드 전용이다. header는 쓰는 동안 산다.
class AgentValueWriter final {
public:
    AgentValueWriter(Allocator& allocator, World& world, AgentReferences& references,
                     EditCommands& commands, const CommandHeader& header) noexcept
        : allocator_(allocator), world_(world), references_(references), commands_(commands),
          header_(header) {
    }

    // object에 path 필드가 있는지다.
    bool HasPath(ObjectHandle object, StringView path) noexcept;
    // object의 path에 value를 쓴다. 실패하면 거짓이고 why에 까닭을 쓴다. 앞서 쓴 멤버는 남으므로
    // 부르는 쪽이 Transaction을 취소한다.
    bool Write(ObjectHandle object, StringView path, JsonValue value,
               StringBuilderBase& why) noexcept;

private:
    struct Target {
        ObjectHandle object;
        const TypeLease* type;
        StringView path;
    };

    bool WriteAt(const Target& target, JsonValue value, StringBuilderBase& why) noexcept;
    // Optional 필드를 켜거나 끈다.
    bool SetOptional(const Target& target, const reflection_text::TextPath& path, bool set,
                     StringBuilderBase& why) noexcept;
    // 꺼진 Optional<struct>를 기본값으로 켠다. 이미 켜졌으면 그대로 둔다.
    bool TurnOnOptional(const Target& target, const reflection_text::TextPath& path,
                        StringBuilderBase& why) noexcept;
    bool WriteMembers(const Target& target, StructView view, JsonValue list,
                      StringBuilderBase& why) noexcept;
    bool WriteScalar(const Target& target, const reflection_text::TextPath& path, StringView text,
                     StringBuilderBase& why) noexcept;
    bool WriteWhole(const Target& target, const reflection_text::TextPath& path, JsonValue value,
                    StringBuilderBase& why) noexcept;
    bool WriteEntity(const Target& target, const reflection_text::TextPath& path, JsonValue value,
                     StringBuilderBase& why) noexcept;
    bool Check(const Target& target, const CommandResult& result, StringBuilderBase& why) noexcept;
    reflection_text::TextCodecOptions Options() noexcept;

    Allocator& allocator_;
    World& world_;
    AgentReferences& references_;
    EditCommands& commands_;
    const CommandHeader& header_;
};

// 명령이 실패한 까닭을 짧게 쓴다.
void WriteAgentCommandFailure(const CommandResult& result, StringBuilderBase& out) noexcept;

} // namespace rocks::editor
