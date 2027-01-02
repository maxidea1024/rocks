#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageActorRef.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Foliage/Cells/FoliageCookedCellData.h>
#include <Foliage/Cells/FoliageEditBlock.h>
#include <Foliage/Cells/FoliageInstanceActor.h>
#include <Foliage/Cells/FoliagePlacedInstance.h>
#include <Foliage/Cells/FoliageRemovedInstances.h>
#include <Foliage/FoliageType.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>

namespace rocks {

class CookedLevelDataReader;
struct FoliageCellEditData;
class NativeEditDataReader;
class NativeEditDataWriter;

// 한 칸에 놓은 식생이다(Docs/Design/Foliage 8.4절 — UE AInstancedFoliageActor의 FoliageInfos).
// 이 컴포넌트는 데이터만 갖는다. 그리고 부딪히는 인스턴스 컴포넌트는 FoliageWorldSubsystem이 여기서
// 읽어 따로 만든다.
//
// 타입과 바닥은 리플렉션 표이고 인스턴스는 그 번호를 적는다. 에셋을 합치거나 옮기는 도구, 쿠킹의
// 의존 찾기, 레벨 복제가 리플렉션 값만 고치기 때문이다. 인스턴스는 타입마다 한 묶음이고 레벨
// 패키지의 행(native 편집 데이터)으로 저장한다. 게임에는 인스턴스의 편집 데이터와 바닥 표가 없다.
//
// 바꾸는 함수는 모두 실패하면 아무것도 바꾸지 않는다. 되돌리기는 기록하지 않는다. 부르는
// 쪽(칠하기)이 자기 단계로 남긴다.
//
// 사용 예:
//   auto block = cell.FindOrAddType(grassType);
//   Array<uint32> ids(FoliageAllocator());
//   if (block && cell.AddInstances(block.Value(), instances, ids)) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Foliage Cell", HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageCellComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageCellComponent(Allocator& allocator) noexcept;

    // 이 칸에 놓은 식생 타입이다. 번호가 묶음 번호다. 지워진 에셋도 자리를 지킨다.
    Span<const SoftObjectRef<FoliageType>> Types() const noexcept {
        return types_.View();
    }

    // 쿠킹한 레벨이 인스턴스를 넣는 hook이다(<Object/CookedLevelData.h>. 레벨 로드가 등록 전에
    // 부른다). 쿠커(FoliageCellDataCooker)가 쓴 FoliageCookedCellData byte를 읽는다. 직접 부르지
    // 않는다. 인스턴스가 없는 칸에는 불리지 않는다. 오류(묶음을 비운다): TryRead의 오류.
    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept;

    // 묶음이 바뀔 때마다 커지는 수다. 보이는 쪽과 찾는 쪽이 견주어 바뀐 묶음만 다시 만든다. 다른
    // 칸의 묶음과도, 지웠다 되살린 칸의 옛 묶음과도 겹치지 않는다. 표 밖이면 0이다.
    uint64 BlockRevision(uint32 block) const noexcept;

    // 타입 표에서 이 묶음의 타입이 앞에 몇 번 나왔는지다. 비어 있는 묶음도 센다. 보통 0이다. 구운
    // 조명이 같은 타입의 묶음을 가리는 번호다(LightBakeInstanceGroup::duplicate). 표 밖이면 0이다.
    uint32 DuplicateNumber(uint32 block) const noexcept;

    // 묶음에 놓은 식생의 수다. 게임이 없앤 것도 센다. 묶음이 표 밖이면 0이다.
    usize InstanceCount(uint32 block) const noexcept;

    // 묶음의 식생을 순서대로 out에 담는다(먼저 비운다). cell은 이 칸의
    // 번호(FoliageCellActor::cell)로 식생마다의 수(FoliageVariation)에 든다. 묶음이 표 밖이면 비운
    // 채 성공이다. 오류: 할당 실패.
    Result<void> CollectInstances(uint32 block, IntVec2 cell,
                                  Array<FoliagePlacedInstance>& out) const noexcept;

    // 게임이 없앤 식생의 묶음 안 번호다(FoliageWorldSubsystem::RemoveInstance). 작은 것부터다.
    // 편집 데이터를 바꾸면 그 묶음의 것은 잊는다.
    Span<const uint32> RemovedInstances(uint32 block) const noexcept;

    // 크기는 놓은 식생을 모두 담은 상자다. 메시의 크기는 source가 식생 타입의 에셋으로 답할 때만
    // 든다. 이 컴포넌트는 메시를 읽지 않으므로 그 밖에는 식생의 자리만 담는다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;
    bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                             ComponentBounds& bounds) const noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 이 칸의 식생이 놓인 바닥이다. FoliageInstance::base가 이 번호다.
    Span<const FoliageBaseRef> Bases() const noexcept {
        return bases_.View();
    }

    // 이 칸에 식생을 심은 볼륨(FoliageVolume)이다. FoliageInstance::volume이 이 번호다. 지운 볼륨의
    // 줄은 비어 있다. 칸 액터의 Level을 기준으로 푼다(World::Resolve).
    Span<const SoftEntityId> Volumes() const noexcept {
        return volumes_.View();
    }

    // 타입마다의 인스턴스다. 등록된 컴포넌트에서는 Types()와 수가 같다.
    Span<const FoliageEditBlock> Blocks() const noexcept {
        return blocks_.View();
    }

    // 묶음에 놓은 식생의 수와 자리, 회전, 크기의 해시다(PlacementHasher, 식생 번호 순). 바닥, 깃발,
    // 볼륨은 들지 않는다. 구운 조명이 지금 식생과 맞는지 견주는 데
    // 쓴다(Docs/Design/Ignis 14.8.12절). 묶음이 바뀐 뒤 처음 부를 때만 모두 훑으므로, 칠하는
    // 동안에는 BlockRevision이 멎기를 기다렸다 부른다. 표 밖이면 빈 묶음과 같다.
    ContentHash PlacementHash(uint32 block) const noexcept;

    // type의 묶음 번호다. 없으면 빈 묶음을 끝에 더한다. 오류: 빈 참조 InvalidArgument, 할당 실패.
    Result<uint32> FindOrAddType(const SoftObjectRef<FoliageType>& type) noexcept;

    // base와 컴포넌트도 변환도 같은 바닥의 번호다. 없으면 끝에 더한다. 바닥이 움직였는데 식생을
    // 아직 맞추지 않았으면 같은 컴포넌트라도 새 번호를 준다. 옛 번호의 식생만 옮겨야 하기
    // 때문이다. 그래서 한 컴포넌트의 번호가 여럿일 수 있다. 오류: 빈 참조 InvalidArgument, 할당
    // 실패.
    Result<uint32> FindOrAddBase(const FoliageBaseRef& base) noexcept;

    // 바닥 base의 줄을 value로 바꾼다. 번호는 그대로다. 바닥이 움직였으면 그 바닥의 인스턴스도 새
    // 변환에 맞춰 옮긴다. value.component가 비어 있으면 지워진 바닥이다: 그 번호는 다시 쓰지 않고
    // FoliageCellEditData::RemoveUnused가 뺀다. 오류(그대로다): base가 표 밖 InvalidArgument, 할당
    // 실패.
    Result<void> SetBase(uint32 base, const FoliageBaseRef& value) noexcept;

    // volume의 번호다. 없으면 끝에 더한다. 오류: 빈 참조 InvalidArgument, 할당 실패.
    Result<uint32> FindOrAddVolume(const SoftEntityId& volume) noexcept;

    // 볼륨 volume의 줄을 value로 바꾼다. 번호는 그대로다. value가 비어 있으면 지워진 볼륨이다: 그
    // 번호는 다시 쓰지 않고 FoliageCellEditData::RemoveUnused가 뺀다. BasesRevision은 바꾸지
    // 않는다. 오류(그대로다): volume이 표 밖 InvalidArgument, 할당 실패.
    Result<void> SetVolume(uint32 volume, const SoftEntityId& value) noexcept;

    // 바닥의 표가 바뀔 때마다 커지는 수다. BlockRevision과 같은 규칙이다. 표가 빈 채면 0이다.
    uint64 BasesRevision() const noexcept {
        return basesRevision_;
    }

    // 묶음 끝에 인스턴스를 더하고 새 식생 번호를 ids 끝에 차례로 붙인다. instances의 id는 보지
    // 않는다. 오류: block이 표 밖이거나 FoliageInstance::Validate가 거부함 InvalidArgument, 식생
    // 번호가 바닥남 CapacityExceeded, 할당 실패.
    Result<void> AddInstances(uint32 block, Span<const FoliageInstance> instances,
                              Array<uint32>& ids) noexcept;

    // 지웠던 인스턴스를 옛 식생 번호로 되살린다(되돌리기). instances는 식생 번호 순이고 어느 것도
    // 지금 묶음에 없어야 한다. 오류: block이 표 밖, 순서가 틀림, 이미 줬던 번호가 아님, 값이 틀림
    // InvalidArgument, 이미 있는 번호 AlreadyExists, 할당 실패.
    Result<void> RestoreInstances(uint32 block, Span<const FoliageInstance> instances) noexcept;

    // 번호가 ids인 인스턴스를 지운다. 순서는 상관없다. 그 식생의 Actor는 표에서만 빠진다. 오류:
    // block이 표 밖이거나 ids에 같은 번호가 둘 InvalidArgument, 없는 번호 NotFound, 할당 실패.
    Result<void> RemoveInstances(uint32 block, Span<const uint32> ids) noexcept;

    // id가 같은 인스턴스를 새 값으로 바꾼다. 오류: block이 표 밖이거나 값이 틀림 InvalidArgument,
    // 없는 번호 NotFound.
    Result<void> SetInstances(uint32 block, Span<const FoliageInstance> instances) noexcept;

    // 식생으로 놓은 Actor의 표다. 묶음 번호와 식생 번호 순이다. Actor 타입(FoliageTypeActor)의
    // 묶음만 갖는다.
    Span<const FoliageActorRef> Actors() const noexcept {
        return actors_.View();
    }

    // Actor의 표가 바뀔 때마다 커지는 수다. BlockRevision과 같은 규칙이다. 표가 빈 채면 0이다.
    uint64 ActorsRevision() const noexcept {
        return actorsRevision_;
    }

    // 식생으로 놓은 Actor의 entityGuid다. 없으면 0이다.
    Guid FindActor(uint32 block, uint32 id) const noexcept;

    // 식생들의 Actor를 적는다. actors는 식생 번호 순이고, Actor가 0이면 표에서 뺀다. Actor를 만들고
    // 지우는 것은 부르는 쪽의 일이다. 오류: block이 표 밖이거나 순서가 틀리거나 같은 번호가 둘
    // InvalidArgument, Actor가 0이 아닌데 식생이 없음 NotFound, 할당 실패.
    Result<void> SetActors(uint32 block, Span<const FoliageInstanceActor> actors) noexcept;

    // 편집 데이터를 통째로 out에 복사한다. 오류(out은 비어 있다): 할당 실패.
    Result<void> CopyEditData(FoliageCellEditData& out) const noexcept;

    // 편집 데이터를 data와 통째로 맞바꾼다. 묶음과 Actor의 표는 새 수(BlockRevision)를 받는다.
    // data는 이 칸의 CopyEditData에서 온 것이어야 하고, 값은 다시 보지 않는다. 두 번 부르면 처음과
    // 같다. 오류(둘 다 그대로다): 타입과 묶음의 수가 다름 InvalidArgument.
    //
    // 되돌리기 단계는 이렇게 맞바꾼 것을 쥐고 있다가 되돌리거나 다시 할 때마다 부른다. 고정한
    // 사본을 넣으면 그사이 늘어난 타입과 다음 식생 번호가 사라진다.
    Result<void> SwapEditData(FoliageCellEditData& data) noexcept;

    // 레벨 저장, 되돌리기, 복제의 hook 짝이다(<Object/NativeEditData.h>). 직접 부르지 않는다.
    //
    // 쓰기: 타입이 없으면 아무것도 쓰지 않는다. 오류: 묶음이 타입보다 많음 InvalidArgument,
    // TryWrite의 오류.
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept;

    // 읽기: 타입, 바닥, 볼륨 표가 이미 채워진 뒤에 불린다. 오류(묶음을 비운다): 타입이 있는데 0
    // byte CorruptData, TryRead의 오류.
    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept;
#endif

protected:
    // 행이 없는 칸(읽기 hook이 불리지 않는다)에 타입 수만큼 빈 묶음을 만들고
    // FoliageWorldSubsystem에 알린다. 묶음이 타입보다 많으면 InvalidArgument와 Error 로그다.
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                  ComponentBounds& local) const noexcept override;

private:
    friend class FoliageWorldSubsystem;

    // 묶음의 식생마다 mesh(없으면 점)를 옮긴 상자를 local에 합친다. hasBounds는 local에 이미 값이
    // 있는지이고 더하면 참이 된다.
    void AddBlockBounds(uint32 block, const ComponentBounds* mesh, ComponentBounds& local,
                        bool& hasBounds) const noexcept;

    // 없앤 식생 하나를 더 적을 자리를 잡는다. 다음 AddRemovedInstance는 실패하지 않는다. 오류: 할당
    // 실패.
    Result<void> ReserveRemovedInstance(uint32 block) noexcept;
    void AddRemovedInstance(uint32 block, uint32 index) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // block이 표 안이면 그 묶음, 아니면 null이다.
    FoliageEditBlock* FindBlock(uint32 block) noexcept;

    // 묶음이 바뀌었음을 적는다.
    void MarkBlockChanged(FoliageEditBlock& block) noexcept;

    // 타입 수만큼 빈 묶음을 채운다.
    Result<void> FillBlocks() noexcept;

    // actors_에서 block과 id의 자리나, 없으면 들어갈 자리다.
    usize LowerActor(uint32 block, uint32 id) const noexcept;

    void MarkActorsChanged() noexcept;
    void MarkBasesChanged() noexcept;
#endif

    ROCKS_PROPERTY(Name = "types") Array<SoftObjectRef<FoliageType>> types_;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Name = "bases") Array<FoliageBaseRef> bases_;
    ROCKS_PROPERTY(EditorOnly, Name = "actors") Array<FoliageActorRef> actors_;
    ROCKS_PROPERTY(EditorOnly, Name = "volumes") Array<SoftEntityId> volumes_;
#endif

    ROCKS_NATIVE() Array<FoliageEditBlock> blocks_;
    // 쿠킹한 레벨에서 읽은 묶음이다. 쿠킹하지 않은 칸은 비어 있다.
    ROCKS_NATIVE() Array<FoliageCookedBlock> cookedBlocks_;
    ROCKS_NATIVE() Array<FoliageRemovedInstances> removed_;
    // 저장하지 않는다. 자리는 모든 빌드에 있다.
    ROCKS_NATIVE() uint64 actorsRevision_ = 0;
    ROCKS_NATIVE() uint64 basesRevision_ = 0;
};

} // namespace rocks
