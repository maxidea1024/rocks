#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ConstructionContext.h>

namespace rocks {

class World;

// World registry에 WorldOnly 객체(Level·Actor·Component)를 World API 밖에서 만들 때 쥐는 허가다
// (Docs/Design/LevelPackage/06-World.ko.md 6.7절 — UE에는 없는 장치다. Rocks World registry는
// RegistryPolicy::worldOnlyCreationKey로 장부 밖 생성을 막는다). World::BeginExternalCreation이
// 발급하고 이동만 된다. 허가가 살아 있는 동안 CreateContext로 키가 든 생성 문맥을 만들 수 있다. 그
// 문맥으로 만든 객체는 World에 편입(AdoptLevel·AdoptActors)하거나 버린다 — 편입하지 않은 객체는
// 장부 밖 객체라 World API가 거부하고, RootRef를 놓으면 GC가 회수한다.
//
// 수명: World보다 먼저 놓는다. 남은 허가가 있으면 World::Shutdown은 Busy다(소멸자까지 남으면
// Fatal). 소유 스레드(World의 Game 스레드)에서만 쓴다.
//
// 사용 예(레벨 로더 — 생성·편입 한 단계 안에서만 쥔다):
//   auto permit = world.BeginExternalCreation();
//   auto context = permit.Value().CreateContext(allocator);
//   ...  // 본문 Stage → CreateObjects·ApplyFields·Commit(*context.Value())
//   auto adopted = world.AdoptLevel(Move(root), Move(options));
class ROCKS_WORLD_API WorldCreationPermit {
public:
    WorldCreationPermit() noexcept = default;
    WorldCreationPermit(WorldCreationPermit&& other) noexcept;
    WorldCreationPermit& operator=(WorldCreationPermit&& other) noexcept;
    WorldCreationPermit(const WorldCreationPermit&) = delete;
    WorldCreationPermit& operator=(const WorldCreationPermit&) = delete;
    ~WorldCreationPermit() noexcept;

    bool IsValid() const noexcept {
        return world_ != nullptr;
    }

    // 이 World registry에 WorldOnly 생성 키를 낸 생성 문맥을 만든다(문맥은 허가보다 먼저 끝낸다).
    // 오류: 빈 허가 InvalidArgument, 할당 실패 OutOfMemory.
    Result<UniquePtr<ConstructionContext>> CreateContext(Allocator& allocator) const noexcept;

    // 편의 복원(LoadObjectGraph의 ObjectGraphLoadOptions::worldOnlyCreationKey)에 넣을 키다. 허가가
    // 살아 있는 그 호출 안에서만 쓰고 보관하지 않는다(키를 쥔 코드는 장부 밖 객체를 만들 수 있다).
    // 빈 허가는 null이다.
    const void* CreationKey() const noexcept;

    // 허가를 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

private:
    friend class World;

    explicit WorldCreationPermit(World& world) noexcept : world_(&world) {
    }

    World* world_ = nullptr;
};

} // namespace rocks
