#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <FoliageTools/Actors/FoliageActorPieces.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <World/Actor.h>

namespace rocks {

class World;

// 액터 식생으로 놓을 Actor의 크기를 재고(Docs/Design/Foliage 9.9절 — UE
// UFoliageType_Actor::UpdateBounds) 정적 메시를 뽑는다. 숨긴 미리보기 Actor 하나를 편집 World에
// 만들어 컴포넌트가 메시를 읽기를 기다린다. 없애면 그 Actor도 없어진다. 타입마다 하나를 두고,
// 타입의 클래스가 바뀌면 다시 만든다.
//
// 사용 예:
//   auto probe = FoliageActorProbe::Begin(world, bush->actorClass);
//   ...                                    // World가 Tick하는 동안 읽는다
//   auto shape = probe.Value().Measure();  // NotReady면 다음 프레임에 다시 묻는다
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageActorProbe {
public:
    // 오류: 빈 클래스 InvalidArgument, 편집 World가 아니면 InvalidArgument, Spawn의 오류.
    static Result<FoliageActorProbe> Begin(World& world,
                                           const ClassRef<Actor>& actorClass) noexcept;

    FoliageActorProbe(FoliageActorProbe&& other) noexcept;
    FoliageActorProbe& operator=(FoliageActorProbe&&) = delete;
    FoliageActorProbe(const FoliageActorProbe&) = delete;
    FoliageActorProbe& operator=(const FoliageActorProbe&) = delete;
    ~FoliageActorProbe() noexcept;

    // 뿌리와 그 아래 컴포넌트를 모두 감싸는 상자와, 그 상자 바닥의 밑동이다. 편집 전용이거나
    // 게임에서 숨기는 컴포넌트는 뺀다. 그런 것뿐이면 크기가 0이다. collisionScale은 채우지 않는다.
    // 오류: World가 아직 에셋을 읽는 중 NotReady, Actor가 그사이 없어짐(World::With의 오류).
    Result<FoliageFitShape> Measure() const noexcept;

    // Actor 대신 그릴 정적 메시들이다(FoliageTypeActor::staticMeshOnly). 메시와 재질이 같은 것은
    // 하나로 묶고, 인스턴스 컴포넌트는 인스턴스마다 펼친다. 메시가 없거나, 편집 전용이거나,
    // 게임에서 보이지 않는 컴포넌트는 뺀다. 휘는 메시(SplineMeshComponent)는 휘지 않은 채로
    // 든다(UE와 같다). 메시를 읽기 전에도 된다. 오류: 할당 실패, Actor가 그사이
    // 없어짐(World::With의 오류).
    //
    // 사용 예는 StoreFoliageActorPieces를 본다.
    Result<Array<CapturedFoliagePiece>> CapturePieces() const noexcept;

private:
    FoliageActorProbe(World& world, ObjectHandle actor) noexcept;

    // Actor의 SceneComponent다. 더한 차례다.
    Result<Array<ObjectHandle>> CollectParts() const noexcept;

    World* world_;
    ObjectHandle actor_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
