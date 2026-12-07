#pragma once

#include <Core/Containers/HashSet.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 객체가 한 Level의 소속인지다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 LP-W4).
enum class LevelMembership : uint8 {
    // Level 자신, Level의 actors에 있는 Actor, Outer 사슬이 그런 Actor에 닿는 객체다(본문에
    // 저장된다).
    Member,
    // 프리팹이 펼친 Actor(Level::spawnedActors — Prefab D15)와 그 아래 객체다. 본문에 저장되지 않고
    // weak 참조는 배치 참조 행으로 간다(Prefab D22).
    ExpandedPrefab,
    // 다른 Level의 Actor·그 아래 객체, 또는 다른 Level 자신이다.
    OtherLevel,
    // World 객체가 아니다(Outer 사슬 끝이 Actor·Level이 아니다).
    OutsideWorld
};

// 한 Level의 소속 판정이다(LP-W4). World 장부가 아니라 객체 그래프만 보므로 편입하지 않은 Level
// (쿠커·복제 hook의 임시 Registry)에서도 쓴다. Build가 Level의 Actor 목록을 색인해 두고, Classify는
// 객체의 outermost로 판정한다(Actor·Level은 Outer가 없다 — LP-W1). 색인을 만든 뒤 Level의 Actor
// 목록이 바뀌면 다시 Build한다. 소유 스레드에서만 쓴다.
//
// 사용 예(저장 검증이 참조 대상마다):
//   LevelMembershipMap membership(allocator);
//   if (auto built = membership.Build(registry, access, level); !built) { return built; }
//   auto kind = membership.Classify(registry, access, target);
//   if (kind && kind.Value() == LevelMembership::OtherLevel) { /* CrossLevelReference */ }
class ROCKS_WORLD_API LevelMembershipMap {
public:
    explicit LevelMembershipMap(Allocator& allocator) noexcept;

    LevelMembershipMap(const LevelMembershipMap&) = delete;
    LevelMembershipMap& operator=(const LevelMembershipMap&) = delete;

    // level의 Actor 목록과 실행 중 생성 목록(spawnedActors)을 색인한다(이전 색인은 버린다). 오류:
    // level이 Level이 아니면 TypeMismatch, 객체 접근 오류(StaleHandle·Destroyed 등)는 그 오류, 할당
    // 실패 OutOfMemory.
    Result<void> Build(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle level) noexcept;

    // object의 소속이다. null handle은 OutsideWorld다. 어느 Level 목록에도 없는 Actor(고아)도
    // OtherLevel이다(본문에 둘 수 없다). 오류: Build 전 NotReady, 객체 접근 오류는 그 오류.
    Result<LevelMembership> Classify(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object) const noexcept;

    ObjectHandle LevelHandle() const noexcept {
        return level_;
    }

private:
    HashSet<ObjectHandle> actors_;
    HashSet<ObjectHandle> spawned_;
    ObjectHandle level_;
};

} // namespace rocks
