#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;

namespace detail {

// 새 Guid를 찾는 키다: 함께 복제한 묶음과 옛 값.
struct ActorDuplicateGuidKey {
    uint32 root = 0;
    Guid old{};

    bool operator==(const ActorDuplicateGuidKey&) const noexcept = default;
};

} // namespace detail

template <>
struct Hash<detail::ActorDuplicateGuidKey> {
    uint64 operator()(const detail::ActorDuplicateGuidKey& value) const noexcept {
        return HashCombine(MixHash(value.root), Hash<Guid>{}(value.old));
    }
};

// Actor 복제 하나가 만든 사본들이다(Docs/Design/Terrain 19.3절). Actor::OnDuplicated와
// Component::OnDuplicated가 받아서, 복제하면 새 값이어야 하는 자기 Guid를 바꾸고 사본끼리의 짝을
// 맞춘다. hook 동안만 유효하다. World 게임 스레드 전용이다.
//
// 사용 예(자기 Guid를 새로 짓고, 자기를 가리키던 값도 같은 새 값으로 바꾼다):
//   Result<void> Board::OnDuplicated(ActorDuplicateContext& context) noexcept {
//       auto fresh = context.FreshGuid(Handle(), boardGuid_);
//       if (!fresh) {
//           return Result<void>::Failure(fresh.Error());
//       }
//       boardGuid_ = fresh.Value();
//       return Actor::OnDuplicated(context);
//   }
class ROCKS_WORLD_API ActorDuplicateContext {
public:
    // allocator는 이 객체보다 오래 산다.
    explicit ActorDuplicateContext(Allocator& allocator) noexcept;

    ActorDuplicateContext(const ActorDuplicateContext&) = delete;
    ActorDuplicateContext& operator=(const ActorDuplicateContext&) = delete;

    // 사본 하나를 더한다(복제하는 쪽이 hook을 부르기 전에). root는 함께 복제한 묶음의 번호다: 고른
    // Actor와 그 일부(Actor::AppendDuplicateParts)는 같은 값이다. 오류: 이미 더한 사본
    // InvalidArgument, 할당 실패.
    Result<void> TryAdd(ObjectHandle copy, ObjectHandle source, uint32 root) noexcept;

    // actor가 이번에 만든 사본 Actor면 그 소스 Actor, 아니면 null이다.
    ObjectHandle SourceOf(ObjectHandle actor) const noexcept;

    // 사본 Actor owner의 묶음에서 old를 대신할 새 Guid다. 같은 묶음의 같은 old에는 늘 같은 값을
    // 주므로, 주인과 그 일부가 서로를 가리키던 Guid가 그대로 이어진다. 묶음이 다르면 값도 다르다.
    // old가 빈 값이면 빈 값이다. 오류: owner가 이번 사본이 아님 InvalidArgument, 난수 오류, 할당
    // 실패.
    Result<Guid> FreshGuid(ObjectHandle owner, const Guid& old) noexcept;

private:
    struct Row {
        ObjectHandle source{};
        uint32 root = 0;
    };

    HashMap<ObjectHandle, Row> rows_;
    HashMap<detail::ActorDuplicateGuidKey, Guid> fresh_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
