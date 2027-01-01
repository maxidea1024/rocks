#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks::editor {

// 에이전트가 없는 필드를 불렀을 때 있는 이름을 알려 준다. 이름이 비슷한 필드가 있으면 그것만,
// 없으면 고칠 수 있는 필드를 선언 순서로 쓴다. Actor면 component의 필드도 본다 — edit과 get이
// component의 필드를 Actor로도 받는다.
//
// 사용 예:
//   AgentFieldNames names(allocator, world);
//   names.Explain(component, "mesh", out);    // Similar: staticMesh (StaticMeshComponent)
//   names.Explain(component, "nothing", out); // StaticMeshComponent has staticMesh, ...
//
// 게임 스레드 전용이다.
class AgentFieldNames final {
public:
    // 타입마다 적는 필드 수의 상한이다. 남은 수는 `+N more`로 적는다.
    static constexpr usize MaxListed = 40;
    // 비슷한 이름을 적는 수의 상한이다.
    static constexpr usize MaxSimilar = 6;

    AgentFieldNames(Allocator& allocator, World& world) noexcept
        : allocator_(allocator), world_(world) {
    }

    // object에 path가 없는 까닭을 쓴다. path가 어디까지 맞는지 보고 그 자리의 이름을 쓴다.
    // 알려 줄 이름이 없으면 아무것도 쓰지 않는다.
    void Explain(ObjectHandle object, StringView path, StringBuilderBase& out) noexcept;

private:
    // path에서 처음으로 없는 이름과, 그 이름을 찾은 타입이다.
    struct Missing {
        // struct 안이면 그 struct, 아니면 비어 있다(객체의 필드).
        StructView inside{};
        StringView name;
        bool found = false;
    };

    static Missing FindMissing(const TypeLease& type, StringView path) noexcept;
    // object와, Actor면 그 component들이다.
    void CollectOwners(ObjectHandle object, Array<ObjectHandle>& owners) noexcept;
    // 고칠 수 있는 필드의 이름을 선언 순서로 모은다. 파생 타입의 것이 기반의 것보다 앞이다.
    void CollectNames(const TypeLease& type, StructView inside, Array<StringView>& names) noexcept;

    Allocator& allocator_;
    World& world_;
};

} // namespace rocks::editor
