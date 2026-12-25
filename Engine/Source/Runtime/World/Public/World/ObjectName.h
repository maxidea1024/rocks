#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 진단 글과 콘솔 명령이 함께 쓰는 객체의 이름이다. 모양은 "Hero#12"다. 앞은 네임스페이스를 뺀
// 클래스 이름이고, 숫자는 World 안에서 한 객체에 하나다.

// 네임스페이스를 뺀 클래스 이름이다. name을 빌린다. 예: rocks::Hero는 "Hero"다.
ROCKS_WORLD_API StringView ShortTypeName(StringView name) noexcept;

// object의 이름을 out에 붙인다. null이면 "none", 사라진 객체면 "gone#12"다. 실패는 out이 기억한다
// (StringBuilderBase::Status).
ROCKS_WORLD_API void AppendObjectName(World& world, ObjectHandle object,
                                      StringBuilderBase& out) noexcept;

// name의 글을 out에 붙인다. 읽을 수 없으면(이름 풀이 없거나 다른 풀의 이름) "?"다. 실패는 out이
// 기억한다.
ROCKS_WORLD_API void AppendNameText(World& world, Name name, StringBuilderBase& out) noexcept;

// 사람이 적은 Actor의 이름이다.
//
// 사용 예:
//   const Optional<ActorName> name = ActorName::Parse("Hero#12");
//   if (name.HasValue() && name.Value().Matches(world, actor)) { ... }
struct ROCKS_WORLD_API ActorName {
    // 클래스 이름이다. 비었으면 어느 클래스든 맞는다. 읽은 글을 빌린다.
    StringView type{};
    // 비었으면 어느 객체든 맞는다.
    Optional<uint32> slot{};

    // "Hero#12", "#12", 클래스 이름 "Hero"를 읽는다. "#" 뒤가 수가 아니면 비었다.
    static Optional<ActorName> Parse(StringView text) noexcept;

    // actor가 이 이름인지다. 네임스페이스는 써도 되고 빼도 되며 대소문자를 가리지 않는다. 파괴
    // 대기면 거짓이다.
    bool Matches(World& world, ObjectHandle actor) const noexcept;
};

// name에 맞는 Actor를 모두 out 끝에 붙인다. 오류: 할당 실패(OutOfMemory).
ROCKS_WORLD_API Result<void> FindNamedActors(World& world, const ActorName& name,
                                             Array<ObjectHandle>& out) noexcept;

// text에 맞는 Actor가 여럿이라 고르라는 글을 out에 적는다. 이름마다 한 줄이다.
ROCKS_WORLD_API void AppendActorChoices(World& world, StringView text,
                                        Span<const ObjectHandle> actors,
                                        StringBuilderBase& out) noexcept;

} // namespace rocks
