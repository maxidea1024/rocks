#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Foliage/Display/FoliageDisplayedInstance.h>
#include <Foliage/Display/FoliageInstancePlace.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class FoliageCellComponent;
class FoliagePaletteActor;
class FoliageTypeSource;

// 놓은 식생을 화면과 충돌로 만드는 World subsystem이다(Docs/Design/Foliage 8.5절, 8.7절). 등록된
// FoliageCellComponent마다 타입 에셋을 읽고 인스턴스 컴포넌트를 만든다. 편집 World, Tryout, 게임이
// 같은 길이다. Foliage 모듈이 World subsystem catalog에 올리므로 플러그인을 켠 프로젝트의 World에
// 생긴다.
//
// 게임과 Tryout에서는 충돌이 있는 식생을 타입이 준비된 첫 Tick에 모두 만든다. 나머지는 한 프레임에
// foliage.max_instances_per_frame개까지다.
//
// 사용 예(총에 맞은 나무를 없앤다):
//   auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
//   if (foliage != nullptr && foliage->FindInstance(hit.component, hit.item)) {
//       (void)foliage->RemoveInstance(hit.component, hit.item);
//   }
//
// 수명: World가 소유한다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGE_API FoliageWorldSubsystem final : public WorldSubsystem {
public:
    FoliageWorldSubsystem() noexcept;
    ~FoliageWorldSubsystem() override;

    // catalog와 WorldDesc에 넣는 형 설명이다(이름 "Foliage").
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 게임에서도 옵션 화면이 바꾼 밀도를 바로 보인다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    bool WantsEditorFrame() const noexcept override {
        return HasPendingInstances();
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 읽는 중인 타입이나 아직 만들지 않은 묶음이 있는지다. 편집 World에서는 마지막 Tick 뒤에 고친
    // 식생이 있어도 참이다. 그때는 지운 식생의 충돌이 남아 있다. World::IsLoadSettled의 답에 들어
    // 있다. 한 자리의 셀만 보는 WorldStreamingSubsystem의 답에는 없으므로 그때는 함께 본다.
    bool HasPendingInstances() const noexcept;

    // 인스턴스 컴포넌트의 index 번이 어느 식생인지다. 충돌 질의의 결과를 그대로 넣는다. 식생의
    // 컴포넌트가 아니거나 번호가 범위 밖이면 비움이다. 편집 World에서 식생을 지우고 다음 Tick이
    // 되기 전에는 지운 것이 아직 보이는데, 그것도 비움이다. 편집 World에서는 식생으로 놓은 Actor의
    // 컴포넌트도 받는다. index는 보지 않는다.
    Optional<FoliageInstancePlace> FindInstance(ObjectHandle component, int32 index) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 위의 반대다: 식생을 보이는 인스턴스다. cell은 FoliageCellComponent, id는
    // FoliageInstance::id다. 메시가 여럿인 식생(FoliageTypeActor::staticMeshOnly)이면 그 첫 것이다.
    // 아직 만들지 않았거나 보이지 않거나 편집 World가 아니면 비움이다.
    //
    // 예: 고른 나무의 자리에 표시를 그린다. 질의에서 자신을 뺄 때는 거꾸로 FindInstance로 견준다.
    Optional<FoliageDisplayedInstance> FindDisplayed(ObjectHandle cell, uint32 block,
                                                     uint32 id) const noexcept;

    // 편집 World에서 actor로 놓은 식생이다. 식생으로 놓지 않은 Actor거나, 놓은 뒤 아직 Tick이 돌지
    // 않았으면 비움이다. 이런 Actor는 Outliner에 나오지 않고 고를 수 없다.
    Optional<FoliageInstancePlace> FindActorInstance(ObjectHandle actor) const noexcept;

    // 위의 반대다: 식생으로 놓은 Actor다. Actor 타입(FoliageTypeActor)의 식생이 아니거나 그 Actor가
    // World에 없으면 null이다. Tick을 기다리지 않는다.
    ObjectHandle FindActor(ObjectHandle cell, uint32 block, uint32 id) const noexcept;

    // 칸의 표에서 뺀 Actor는 다음 Tick에 Outliner로 돌아간다. 표에서 먼저 빼고 나중에 지우는
    // 도구는 그사이 Actor를 잡아 둔다. 놓은 뒤에도 있고 표에 없으면 돌아간다. 편집 World에서만
    // 뜻이 있다. HoldActor의 오류: 초기화 전 NotReady, 할당 실패.
    //
    // 예: 지우개가 숨긴 Actor를 획이 끝날 때까지 잡아 둔다.
    Result<void> HoldActor(ObjectHandle actor) noexcept;
    void ReleaseActor(ObjectHandle actor) noexcept;

    // 식생을 화면에서 집을 수 있게 한다. 처음은 거짓이라 집기가 식생을 지나쳐 뒤의 것을 찾는다.
    // 컴포넌트를 다시 만들지 않는다. 식생으로 놓은 Actor는 이 값과 상관없이 집힌다.
    void SetPickable(bool isPickable) noexcept;
    bool IsPickable() const noexcept;

    // 편집하는 타입을 답할 소스다. 소스가 답하는 타입은 저장된 에셋보다 먼저 보인다. source를
    // 빌리므로 사라지기 전에 null을 넣는다. 그러면 저장된 에셋으로 돌아간다.
    void SetTypeSource(FoliageTypeSource* source) noexcept;

    // 소스의 types가 바뀌었거나 닫혔다. 비었으면 모두 다시 본다. 다음 Tick이 읽고, 보이는 것이
    // 달라진 타입만 다시 만든다.
    //
    // 예(편집기의 서비스): foliage->TypesChanged(packages);
    void TypesChanged(Span<const AssetId> types) noexcept;

    // 편집 World에 등록된 팔레트(FoliagePaletteActor)다. 보통 하나거나 없고, 병합한 레벨에서는
    // 둘일 수 있다. 다음에 World를 바꿀 때까지 유효하다.
    Span<const ObjectHandle> Palettes() const noexcept;

    // 편집 World에 등록된 식생을 뿌리는 볼륨(FoliageVolume)과 막는 볼륨(FoliageBlockingVolume)이다.
    // 등록한 차례다. 다음에 World를 바꿀 때까지 유효하다.
    //
    // 예(레벨의 볼륨을 모두 다시 뿌린다):
    //   for (const ObjectHandle volume : foliage->Volumes()) { ... }
    Span<const ObjectHandle> Volumes() const noexcept;
    Span<const ObjectHandle> BlockingVolumes() const noexcept;
#endif

    // 게임에서 식생 하나를 없앤다. 메시가 여럿인 식생이면 모두 없앤다. 콘솔 변수로 밀도를 바꿔도
    // 돌아오지 않고, 칸이 내려갔다 올라오면 돌아온다. 저장 게임에 남기는 것은 게임의 일이다. 그
    // 컴포넌트의 다른 인스턴스의 번호가 바뀔 수 있다. 오류(그대로다): 게임이나 Tryout World가
    // 아니면 Unsupported, 식생의 컴포넌트가 아니면 NotFound, 번호가 범위 밖이면 InvalidArgument,
    // 할당 실패 OutOfMemory.
    Result<void> RemoveInstance(ObjectHandle component, int32 index) noexcept;

    // 등록된 칸(FoliageCellComponent)을 모두 등록한 차례로 out 뒤에 붙인다. 숨긴 칸과 옮긴 칸도
    // 들고, 지우는 중인 칸은 빠진다. 오류: 할당 실패(out은 그대로다).
    Result<void> AppendCells(Array<ObjectHandle>& out) const noexcept;

    // 칸의 묶음 하나를 보이는 컴포넌트를 out 뒤에 붙인다. 아직 만들지 않았거나 없는 칸이면 붙이지
    // 않는다. 오류: 할당 실패(out은 그대로다).
    Result<void> AppendComponents(ObjectHandle cell, uint32 block,
                                  Array<ObjectHandle>& out) const noexcept;

    // 참이면 foliage.density_scale을 1로 본다. 식생을 칠하는 사람은 모든 인스턴스를 봐야 한다.
    void SetDensityScalingPaused(bool paused) noexcept;
    bool IsDensityScalingPaused() const noexcept;

private:
    friend class FoliageBlockingVolume;
    friend class FoliageCellComponent;
    friend class FoliagePaletteActor;
    friend class FoliageVolume;

    struct State;

    // World::IsLoadSettled에 답한다.
    static bool IsLoadSettled(void* owner, World& world, StringBuilderBase* waiting) noexcept;

    // 칸 컴포넌트의 등록 hook이 부른다.
    void RegisterCell(const FoliageCellComponent& cell) noexcept;
    void UnregisterCell(ObjectHandle cell) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 각 Actor의 등록 hook이 부른다.
    void RegisterPalette(ObjectHandle palette) noexcept;
    void UnregisterPalette(ObjectHandle palette) noexcept;
    void RegisterVolume(ObjectHandle volume) noexcept;
    void UnregisterVolume(ObjectHandle volume) noexcept;
    void RegisterBlockingVolume(ObjectHandle volume) noexcept;
    void UnregisterBlockingVolume(ObjectHandle volume) noexcept;
#endif

    UniquePtr<State> state_;
};

} // namespace rocks

// 다른 모듈(식생 모드, 게임)이 GetSubsystem으로 찾으므로 모듈 사이에 같은 키를 export한다
// (World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::FoliageWorldSubsystem, ROCKS_FOLIAGE_API)
