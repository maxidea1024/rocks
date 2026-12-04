#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelMembership.h>

#include <Object/ObjectAccessContext.h>

namespace rocks {

LevelMembershipMap::LevelMembershipMap(Allocator& allocator) noexcept : actors_(allocator) {
}

Result<void> LevelMembershipMap::Build(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle level) noexcept {
    level_ = {};
    actors_.Clear();
    ObjectAccessScope scope(access);
    auto borrowed = registry.Resolve<rocks::Level>(access, level);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    const Span<const ObjectHandle> listed = owner.Value()->Actors();
    if (auto reserved = actors_.Reserve(listed.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : listed) {
        if (actor.IsNull()) {
            continue;
        }

        if (auto added = actors_.Add(actor); !added) {
            actors_.Clear();
            return Result<void>::Failure(added.Error());
        }
    }

    level_ = level;
    return Result<void>::Success();
}

Result<LevelMembership> LevelMembershipMap::Classify(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle object) const noexcept {
    if (level_.IsNull()) {
        return Result<LevelMembership>::Failure(ErrorCode::NotReady);
    }

    if (object.IsNull()) {
        return Result<LevelMembership>::Success(LevelMembership::OutsideWorld);
    }

    // Actor·Level은 Outer가 없으므로(LP-W1) outermost 하나로 판정한다: Level 자신이거나 그 아래,
    // 또는 Level 목록의 Actor이거나 그 아래면 소속이다.
    ObjectAccessScope scope(access);
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<LevelMembership>::Failure(outermost.Error());
    }

    const ObjectHandle top = outermost.Value();
    if (top == level_ || actors_.Contains(top)) {
        return Result<LevelMembership>::Success(LevelMembership::Member);
    }

    // 다른 Level·Actor(어느 Level 목록에도 없는 Actor 포함)면 OtherLevel, 아니면 World 객체가
    // 아니다. 타입이 아닌 것(TypeMismatch)만 "아니다"로 보고, 접근 오류는 그대로 돌려준다.
    auto actor = registry.Resolve<Actor>(access, top);
    if (actor) {
        return Result<LevelMembership>::Success(LevelMembership::OtherLevel);
    }

    if (actor.Error() != ErrorCode::TypeMismatch) {
        return Result<LevelMembership>::Failure(actor.Error());
    }

    auto level = registry.Resolve<rocks::Level>(access, top);
    if (level) {
        return Result<LevelMembership>::Success(LevelMembership::OtherLevel);
    }

    if (level.Error() != ErrorCode::TypeMismatch) {
        return Result<LevelMembership>::Failure(level.Error());
    }

    return Result<LevelMembership>::Success(LevelMembership::OutsideWorld);
}

} // namespace rocks
