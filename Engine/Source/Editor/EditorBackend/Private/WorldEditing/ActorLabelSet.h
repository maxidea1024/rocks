#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// ASCII 대소문자를 무시하는 이름 키다.
struct ActorLabelHash {
    uint64 operator()(const String& value) const noexcept {
        return MixHash(HashStringBytesIgnoringAsciiCase(value.View()));
    }

    uint64 operator()(StringView value) const noexcept {
        return MixHash(HashStringBytesIgnoringAsciiCase(value));
    }
};

struct ActorLabelEqual {
    bool operator()(const String& left, const String& right) const noexcept {
        return EqualsIgnoringAsciiCase(left.View(), right.View());
    }

    bool operator()(const String& left, StringView right) const noexcept {
        return EqualsIgnoringAsciiCase(left.View(), right);
    }
};

// 한 앞부분에서 모두 쓰인 숫자 구간이다([first, end)).
struct ActorLabelRun {
    uint64 first = 0;
    uint64 end = 0;
};

// 겹치지 않는 Actor 이름 여럿을 짓는다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.6절).
// World를 한 번만 훑고 지은 이름을 더해 가므로 Actor 수천을 복제해도 매번 훑지 않는다. 짓는 규칙은
// MakeUniqueActorLabel과 같다. 하나만 지으면 이름을 모아 두지 않는 그쪽을 쓴다.
//
// 사용 예:
//   ActorLabelSet labels(allocator);
//   if (auto collected = labels.Collect(world); !collected) { return collected; }
//   (void)labels.MakeUnique("Cube", first);   // "Cube2"
//   (void)labels.MakeUnique("Cube", second);  // "Cube3"
class ActorLabelSet {
public:
    explicit ActorLabelSet(Allocator& allocator) noexcept
        : allocator_(allocator), names_(allocator), runs_(allocator) {
    }

    // world의 Actor(파괴 대기 제외)와 놓은 prefab 인스턴스의 이름을 모은다. 오류: Actor·타입을 읽지
    // 못함, 할당 실패.
    Result<void> Collect(World& world) noexcept;

    // base에서 겹치지 않는 이름을 지어 out에 쓰고 묶음에 더한다. 숫자를 붙여
    // Actor::MaxLabelBytes를 넘으면 앞부분을 UTF-8 글자 경계에서 줄인다. base가 out을 가리키면 안
    // 된다. 오류: 빈 base InvalidArgument, 할당 실패(out은 비어 있다).
    Result<void> MakeUnique(StringView base, String& out) noexcept;

private:
    Result<void> Add(StringView name) noexcept;
    // prefix 뒤에 start보다 큰 숫자 가운데 처음 비는 것을 붙여 out에 쓰고 그 숫자를 돌려준다.
    Result<uint64> FindFree(StringView prefix, uint64 start, String& out) const noexcept;
    // prefix의 (start, taken] 숫자가 모두 쓰였다고 적는다.
    Result<void> NoteRun(StringView prefix, uint64 start, uint64 taken) noexcept;

    Allocator& allocator_;
    HashSet<String, ActorLabelHash, ActorLabelEqual> names_;
    HashMap<String, ActorLabelRun, ActorLabelHash, ActorLabelEqual> runs_;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
