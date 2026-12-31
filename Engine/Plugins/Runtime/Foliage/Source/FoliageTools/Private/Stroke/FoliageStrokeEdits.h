#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Search/FoliageFoundInstance.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Meta/TypeSchema.h>

#include "FoliageStrokeActors.h"

namespace rocks {

struct FoliageCommit;
class FoliageInstanceSearch;
class World;

// 획이 칸을 고치는 길이다(Docs/Design/Foliage 9.7.3절). 고치면서 식생마다 처음 값을 기억하고 검색
// 구조에 알린다. 여러 번 고친 식생도 처음 값은 하나다. 획 안에서 더했다가 지운 것은 남지 않는다.
class FoliageStrokeEdits {
public:
    FoliageStrokeEdits(World& world, FoliageInstanceSearch& search) noexcept;

    // 묶음에 instances를 더하고 새 식생 번호를 instances에 적는다. actorClass가 0이 아니면 그
    // Actor로 보인다. 오류(그대로다): FoliageCellComponent::AddInstances의 오류. 미리보기를 만들지
    // 못한 오류면 식생은 더해졌다.
    Result<void> Add(ObjectHandle cell, uint32 block, Span<FoliageInstance> instances,
                     TypeId actorClass = {}) noexcept;

    // 번호가 ids인 식생을 지운다. 식생의 Actor는 숨긴다. 오류(그대로다):
    // FoliageCellComponent::RemoveInstances의 오류. Actor를 숨기지 못한 오류면 식생은 지워졌다.
    Result<void> Remove(ObjectHandle cell, uint32 block, Span<const uint32> ids) noexcept;

    // 번호가 instance.id인 식생을 instance로 바꾸고 그 Actor를 옮긴다. 오류(그대로다):
    // FoliageCellComponent::SetInstances의 오류. Actor를 옮기지 못한 오류면 식생은 바뀌었다.
    Result<void> Set(ObjectHandle cell, uint32 block, const FoliageInstance& instance) noexcept;

    // 이 획이 더한 식생인지다.
    bool IsAdded(const FoliageInstanceKey& key) const noexcept;

    // 획을 시작할 때 구(월드 cm) 안에 있던 type의 수다. now는 지금 구 안에 있는 것이다.
    usize CountAtStart(const SoftObjectRef<FoliageType>& type, const Vec3d& center, double radius,
                       Span<const FoliageFoundInstance> now) const noexcept;

    // 획을 끝낼 때 기록할 것을 out에 만든다. 바뀐 묶음마다 하나이고, 처음 값으로 돌아온 식생은
    // 빠진다. 그래서 바뀐 것이 없는 묶음과 그사이 없어진 칸도 빠진다. 액터 식생이면 새 Actor의
    // 번호를 정해 칸에 적고, 획 동안의 미리보기를 거둔다. 실패하면 Revert로 되돌린다. 오류: 할당
    // 실패, 난수를 얻지 못함, Actor를 옮기지 못함.
    Result<void> BuildCommit(FoliageCommit& out) noexcept;

    // 고친 것을 모두 처음 값으로 되돌린다. 되돌리지 못한 묶음은 Error를 남긴다.
    void Revert() noexcept;

private:
    struct Edit {
        ObjectHandle cell;
        uint32 block = 0;
        // 획을 시작할 때 있던 식생 가운데 고치거나 지운 것의 처음 값이다.
        HashMap<uint32, FoliageInstance> originals{FoliageAllocator()};
        // 획이 더했고 아직 있는 식생이다.
        HashSet<uint32> added{FoliageAllocator()};
        // 획이 지운 식생의 Actor(entityGuid)다.
        HashMap<uint32, Guid> removedActors{FoliageAllocator()};
        // 더한 식생의 Actor 클래스다. Actor를 놓지 않는 묶음이면 0이다.
        TypeId actorClass{};
    };

    Edit* FindKnown(ObjectHandle cell, uint32 block) const noexcept;
    // 없으면 만든다.
    Result<Edit*> FindEdit(ObjectHandle cell, uint32 block) noexcept;
    Result<void> BuildChange(const Edit& edit, FoliageBlockChange& out) const noexcept;
    // 더한 식생마다 Actor의 번호를 정해 칸의 표에 적는다.
    Result<void> AssignActors(const Edit& edit) noexcept;

    World* world_;
    FoliageInstanceSearch* search_;
    // 처음 고친 차례다.
    Array<UniquePtr<Edit>> edits_{FoliageAllocator()};
    FoliageStrokeActors actors_;
};

} // namespace rocks
