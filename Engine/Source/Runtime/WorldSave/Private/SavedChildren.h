#pragma once

#include "SavedActor.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

// ChildActorComponent가 만든 Actor의 저장된 상태다(Docs/Design/EngineRuntime 47.14절).
namespace rocks::world_save {

// 이번 World에서 자식의 기록을 어떻게 했는지다. 저장하지 않는다.
enum class SavedChildState : uint8 {
    // 아직 쓰지 않았다.
    Waiting,
    // 지금 있는 자식의 것이다.
    Used,
    // 게임이 그 자식을 없앴다. 다음에 담을 때 버린다.
    Ended,
};

struct SavedChild {
    explicit SavedChild(Allocator& allocator) noexcept : values(allocator) {
    }

    // 바로 위 부모와, 자식이 아닌 가장 바깥 부모의 Entity ID다.
    Guid parent;
    Guid root;
    // root를 레벨이 줬다.
    bool rootFromLevel = false;
    TypeId type;
    // 위치는 담지 않는다. 달라진 값이 없어도 자손의 기록이 있으면 항목은 있다.
    SavedActor values;
    SavedChildState state = SavedChildState::Waiting;
};

// 자식의 Entity ID가 열쇠인 기록이다. 부모의 ID로 자손을 찾는다.
class SavedChildren {
public:
    // 기록 하나에서 root까지의 한도다. 깨진 파일의 고리에서 ReachesRoot가 멈추게 한다.
    static constexpr uint32 MaxDepth = 64;

    explicit SavedChildren(Allocator& allocator) noexcept
        : allocator_(&allocator), records_(allocator), byParent_(allocator) {
    }

    SavedChild* Find(const Guid& entity) noexcept {
        return records_.Find(entity);
    }

    const SavedChild* Find(const Guid& entity) const noexcept {
        return records_.Find(entity);
    }

    usize Count() const noexcept {
        return records_.Count();
    }

    // visit(const Guid& entity, SavedChild& child)를 부른다. 그 안에서 항목을 더하거나 빼지 않는다.
    template <class Visit>
    void ForEach(Visit&& visit) noexcept {
        records_.ForEach(visit);
    }

    template <class Visit>
    void ForEach(Visit&& visit) const noexcept {
        records_.ForEach(visit);
    }

    // entity의 기록을 넣거나 바꾼다. 실패하면 있던 기록은 그대로다.
    ROCKS_WORLDSAVE_API Result<void> Set(const Guid& entity, SavedChild&& child) noexcept;

    // entity의 기록과 그 자손의 것을 버린다.
    ROCKS_WORLDSAVE_API void Erase(const Guid& entity) noexcept;

    // parent 아래의 기록을 모두 버린다. parent는 자식이 아니어도 된다.
    ROCKS_WORLDSAVE_API void EraseUnder(const Guid& parent) noexcept;

    bool HasUnder(const Guid& parent) const noexcept {
        return byParent_.Contains(parent);
    }

    // child에서 root까지 부모의 기록이 모두 있는지다.
    ROCKS_WORLDSAVE_API bool ReachesRoot(const SavedChild& child) const noexcept;

private:
    void Unlink(const Guid& entity, const Guid& parent) noexcept;

    Allocator* allocator_;
    HashMap<Guid, SavedChild> records_;
    // 부모의 ID에서 그 바로 아래 기록으로 간다. 빈 목록은 두지 않는다.
    HashMap<Guid, Array<Guid>> byParent_;
};

} // namespace rocks::world_save
