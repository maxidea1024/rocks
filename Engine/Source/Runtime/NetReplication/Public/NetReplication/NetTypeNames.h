#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>

// 로그와 콘솔에 보이는 이름이다(Docs/Design/GameNetworking 6.41절). 코드의 이름(rocks::Door,
// open_)이 아니라 도구 이름(Door, open)을 쓴다. net.object가 찾는 이름과 같아야 로그에서 본 이름을
// 그대로 넣을 수 있다. 도구 이름이 없는 타입과 필드면 코드의 이름이다.
namespace rocks::net {

inline StringView NetToolName(Span<const char> toolName, Span<const char> name) noexcept {
    return toolName.Size() != 0 ? StringView(toolName.Data(), toolName.Size())
                                : StringView(name.Data(), name.Size());
}

// 결과는 type이 사는 동안 유효하다.
inline StringView NetTypeName(const TypeLease& type) noexcept {
    return NetToolName(type.Schema().toolName, type.Schema().name);
}

StringView NetTypeName(const TypeLease&& type) = delete;

inline StringView NetFieldName(const FieldSchema& field) noexcept {
    return NetToolName(field.toolName, field.name);
}

inline StringView NetEnumeratorName(const EnumeratorSchema& value) noexcept {
    return NetToolName(value.toolName, value.name);
}

// "Door::Open"을 쓴다. rpc는 type의 RPC 번호다. 클래스는 그 RPC를 선언한 것이다. 파생 타입에서
// 불러도 이름이 같아야 로그에서 본 이름을 net.rpcs에 넣을 수 있다.
inline void AppendNetRpcName(StringBuilderBase& out, const TypeLease& type, uint32 rpc) noexcept {
    const TypeSchema& owner = type.NetRpcOwner(rpc);
    const FunctionSchema& function = type.NetRpcAt(rpc);
    out.AppendFormat("{}::{}", NetToolName(owner.toolName, owner.name),
                     NetToolName(function.toolName, function.name));
}

} // namespace rocks::net
