#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor::detail {

// Actor 이름을 앞부분과 끝 숫자로 가른 것이다(UE FActorLabelUtilities::SplitActorLabel). 끝 숫자가
// 없거나 너무 길면(9자리 초과 — UE int32) prefix가 이름 전체이고 index는 1이다.
struct ActorLabelParts {
    StringView prefix;
    uint64 index = 1;
};

// 예: "Light5" → {"Light", 5}, "Light" → {"Light", 1}.
ActorLabelParts SplitActorLabel(StringView label) noexcept;

// prefix 뒤에 index의 10진 숫자를 붙여 out에 쓴다. 오류: 할당 실패.
Result<void> FormatActorLabel(StringView prefix, uint64 index, String& out) noexcept;

// text를 limit byte 이하의 UTF-8 글자 경계에서 자른다. 결과는 text를 가리킨다.
StringView CutActorLabel(StringView text, usize limit) noexcept;

// actor의 보이는 이름(label, 비었으면 타입 도구 이름, 없으면 타입 이름 — Outliner 행과 같다)으로
// visit(StringView) → Result<void>를 부른다. 이름은 부르는 동안만 산다. 오류: Actor·타입을 읽지
// 못함, visit의 오류.
template <class Visit>
Result<void> VisitShownActorLabel(World& world, ObjectHandle actor, Visit&& visit) noexcept {
    Result<void> visited = Result<void>::Success();
    bool empty = false;
    auto read = world.With<Actor>(actor, [&](Actor& value) noexcept {
        const StringView label = value.Label();
        empty = label.IsEmpty();
        if (!empty) {
            visited = visit(label);
        }
    });
    if (!read) {
        return read;
    }

    if (!empty || !visited) {
        return visited;
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const auto& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return visit(StringView(name.Data(), name.Size()));
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
