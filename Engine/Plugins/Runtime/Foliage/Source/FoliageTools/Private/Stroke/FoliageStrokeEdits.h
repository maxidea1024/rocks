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
#include <FoliageTools/Search/FoliageRowKey.h>
#include <FoliageTools/Stroke/FoliageBaseChange.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <FoliageTools/Stroke/FoliageRowChanges.h>
#include <FoliageTools/Stroke/FoliageVolumeChange.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Meta/TypeSchema.h>

#include "FoliageStrokeActors.h"

namespace rocks {

class FoliageChangeSink;
struct FoliageCommit;
class FoliageInstanceSearch;
class World;

// 획이 칸을 고치는 길이다(Docs/Design/Foliage 9.7.3절). 고치면서 식생마다 처음 값을 기억하고 검색
// 구조에 알린다. 여러 번 고친 식생도 처음 값은 하나다. 획 안에서 더했다가 지운 것은 남지 않는다.
class FoliageStrokeEdits {
public:
    ROCKS_FOLIAGETOOLS_API FoliageStrokeEdits(World& world, FoliageInstanceSearch& search) noexcept;

    // 묶음에 instances를 더하고 새 식생 번호를 instances에 적는다. actorClass가 0이 아니면 그
    // Actor로 보인다. 오류(그대로다): FoliageCellComponent::AddInstances의 오류. 미리보기를 만들지
    // 못한 오류면 식생은 더해졌다.
    Result<void> Add(ObjectHandle cell, uint32 block, Span<FoliageInstance> instances,
                     TypeId actorClass = {}) noexcept;

    // 번호가 ids인 식생을 지운다. 식생의 Actor는 숨긴다. 오류(그대로다):
    // FoliageCellComponent::RemoveInstances의 오류. Actor를 숨기지 못한 오류면 식생은 지워졌다.
    ROCKS_FOLIAGETOOLS_API Result<void> Remove(ObjectHandle cell, uint32 block,
                                               Span<const uint32> ids) noexcept;

    // 번호가 같은 식생을 instances의 값으로 바꾸고 그 Actor나 미리보기를 옮긴다. 한 묶음의 것을 한
    // 번에 넘기면 빠르다. 같은 번호는 한 번만 든다. 오류(그대로다):
    // FoliageCellComponent::SetInstances의 오류. Actor를 옮기지 못한 오류면 식생은 바뀌었다.
    Result<void> Set(ObjectHandle cell, uint32 block,
                     Span<const FoliageInstance> instances) noexcept;

    // 칸의 바닥 base의 줄을 value로 바꾼다. 그 바닥의 식생은 부르는 쪽이 Set으로 옮긴다. 오류(
    // 그대로다): FoliageCellComponent::SetBase의 오류.
    Result<void> SetBase(ObjectHandle cell, uint32 base, const FoliageBaseRef& value) noexcept;

    // 칸의 볼륨 volume의 줄을 value로 바꾼다. 그 볼륨의 식생은 부르는 쪽이 지운다. 오류(그대로다):
    // FoliageCellComponent::SetVolume의 오류.
    ROCKS_FOLIAGETOOLS_API Result<void> SetVolume(ObjectHandle cell, uint32 volume,
                                                  const SoftEntityId& value) noexcept;

    // MoveTo가 옮긴 식생의 Actor를 어떻게 할지다.
    enum class MovedActors : uint8 {
        // 같은 Actor를 새 줄이 가리킨다.
        Keep,
        // 옛 Actor는 지우고 actorClass의 새 Actor를 놓는다.
        Replace
    };

    // cell의 묶음에서 번호가 ids인 식생을 빼고 newCell의 묶음에 instances로 넣는다. 둘은 차례와
    // 수가 같다. 새 식생 번호를 instances에 적는다. 획을 시작할 때 있던 것이면 기록은 한쪽에서
    // 지우고 다른 쪽에 더한 것이다. 획이 끝날 때 부르므로 미리보기를 놓지 않는다. Actor가 없던
    // 식생은 actorClass가 0이 아니면 새 Actor를 받는다. 오류: 두 묶음이 같거나 수가 다름
    // InvalidArgument, Add와 Remove의 오류, FoliageCellComponent::SetActors의 오류. 오류를 주면
    // 부르는 쪽이 획을 되돌린다.
    Result<void> MoveTo(ObjectHandle cell, uint32 block, Span<const uint32> ids,
                        ObjectHandle newCell, uint32 newBlock, Span<FoliageInstance> instances,
                        TypeId actorClass, MovedActors actors) noexcept;

    // 이 획이 더한 식생인지다.
    bool IsAdded(const FoliageInstanceKey& key) const noexcept;

    // 획을 시작할 때 구(월드 cm) 안에 있던 type의 수다. now는 지금 구 안에 있는 것이다.
    usize CountAtStart(const SoftObjectRef<FoliageType>& type, const Vec3d& center, double radius,
                       Span<const FoliageFoundInstance> now) const noexcept;

    // 고친 것을 sink에 한 번에 기록한다. 바뀐 것이 있으면 참이다. 바뀐 것이 없거나 실패하면
    // 기록하지 않으므로 부르는 쪽이 Revert한다. 오류: BuildCommit과 CommitFoliage의 오류.
    ROCKS_FOLIAGETOOLS_API Result<bool> Commit(FoliageChangeSink& sink) noexcept;

    // 고친 것을 모두 처음 값으로 되돌린다. 되돌리지 못한 묶음은 Error를 남긴다.
    ROCKS_FOLIAGETOOLS_API void Revert() noexcept;

private:
    // 획을 끝낼 때 기록할 것을 out에 만든다. 바뀐 묶음마다 하나이고, 처음 값으로 돌아온 식생과
    // 바닥의 줄은 빠진다. 그래서 바뀐 것이 없는 묶음과 그사이 없어진 칸도 빠진다. 액터 식생이면 새
    // Actor의 번호를 정해 칸에 적고, 획 동안의 미리보기를 거둔다. 실패하면 Revert로 되돌린다. 오류:
    // 할당 실패, 난수를 얻지 못함, Actor를 옮기지 못함.
    Result<void> BuildCommit(FoliageCommit& out) noexcept;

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
        // 다른 묶음에서 Actor와 함께 옮겨 온 식생이 있는지다.
        bool hasMovedActors = false;
    };

    Edit* FindKnown(ObjectHandle cell, uint32 block) const noexcept;
    // 묶음에 instances를 더하고 번호를 적는다. Actor는 보지 않는다.
    Result<Edit*> AddInstances(ObjectHandle cell, uint32 block,
                               Span<FoliageInstance> instances) noexcept;
    // 식생을 지우고, 그 Actor를 actors에 담는다. Actor는 숨기지 않는다.
    Result<void> RemoveInstances(ObjectHandle cell, uint32 block, Span<const uint32> ids,
                                 Array<Guid>& actors) noexcept;
    // 없으면 만든다.
    Result<Edit*> FindEdit(ObjectHandle cell, uint32 block) noexcept;
    Result<void> BuildChange(const Edit& edit, FoliageBlockChange& out) const noexcept;
    // 바뀐 바닥과 볼륨의 줄을 out에 더한다. 없어진 칸의 것은 빠진다.
    Result<void> BuildBaseChanges(Array<FoliageBaseChange>& out) const noexcept;
    Result<void> BuildVolumeChanges(Array<FoliageVolumeChange>& out) const noexcept;
    // 더한 식생 가운데 Actor가 없는 것마다 Actor의 번호를 정해 칸의 표에 적는다.
    Result<void> AssignActors(const Edit& edit) noexcept;

    World* world_;
    FoliageInstanceSearch* search_;
    // 처음 고친 차례다.
    Array<UniquePtr<Edit>> edits_{FoliageAllocator()};
    // 칸과 묶음으로 edits_를 찾는다.
    HashMap<FoliageRowKey, Edit*> known_{FoliageAllocator()};
    // 고친 바닥의 처음 줄이다. after는 기록할 때 채운다.
    Array<FoliageBaseChange> bases_{FoliageAllocator()};
    HashSet<FoliageRowKey> knownBases_{FoliageAllocator()};
    // 고친 볼륨의 처음 줄이다. 몇 되지 않으므로 차례로 찾는다.
    Array<FoliageVolumeChange> volumes_{FoliageAllocator()};
    FoliageStrokeActors actors_;
};

} // namespace rocks
