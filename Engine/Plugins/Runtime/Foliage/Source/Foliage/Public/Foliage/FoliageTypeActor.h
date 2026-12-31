#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Foliage/FoliageActorPiece.h>
#include <Foliage/FoliageType.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefArray.h>
#include <Object/StructRefArray.h>
#include <World/Actor.h>

namespace rocks {

// Actor를 놓는 식생이다(Docs/Design/Foliage 9.9절 — UE UFoliageType_Actor). 스크립트가 있거나
// 컴포넌트가 여럿인 것(불이 붙는 나무, 새가 앉는 덤불)을 칠해서 놓을 때 쓴다. 놓은 Actor는 레벨에
// 저장되는 보통 Actor이고, 게임에는 Actor만 있다. 그래서 그리기와 충돌 값은 이 에셋이 아니라
// Actor의 것이다. staticMeshOnly를 켜면 Actor를 놓지 않고 그 정적 메시만 인스턴스로 그리며, 그때는
// 이 에셋의 값을 쓴다.
//
// 인스턴스 메시보다 훨씬 무겁다. 기본 밀도와 반지름이 정적 메시 식생보다 성긴 까닭이다(UE와 같다).
//
// 사용 예(에셋을 만드는 도구):
//   pointer->actorClass = ClassRef<Actor>::Of<BurningTree>();
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_FOLIAGE_API FoliageTypeActor final : public FoliageType {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float DefaultDensity = 10.0f;
    static constexpr float DefaultRadius = 500.0f;

    explicit FoliageTypeActor(Allocator& allocator) noexcept;

    // FoliageType의 검사에 더해, actorClass가 비거나 pieces가 pieceMaterials 밖을 가리키면
    // InvalidArgument다. UE는 클래스가 비면 빈 Actor를 놓는다.
    Result<void> ValidateValues() const noexcept override;

    // 놓은 식생마다 Actor가 있는 타입인지다. 아니면 정적 메시 식생처럼 인스턴스로 그린다.
    bool PlacesActors() const noexcept {
        return !staticMeshOnly;
    }

    ROCKS_PROPERTY(Edit, Category = "Actor", Help = "Actor class placed by this foliage.")
    ClassRef<Actor> actorClass;

    ROCKS_PROPERTY(Edit, Category = "Actor",
                   Help = "Draw only the static meshes of the actor, as instances. No actors are "
                          "placed, so scripts and other components of the actor do nothing.")
    bool staticMeshOnly = false;

    // staticMeshOnly일 때 그릴 것이다. StoreFoliageActorPieces(<FoliageTools/Actors/
    // FoliageActorPieces.h>)가 적는다. 클래스가 바뀌면 낡는다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Actor") StructRefArray<FoliageActorPiece> pieces;
    // 조각들의 재질을 이어 둔 것이다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Actor") ObjectRefArray<MaterialBase> pieceMaterials;

#if ROCKS_WITH_EDITOR_DATA
    // 이름과 달리 Actor를 붙이지 않는다. 바닥을 기억해 바닥이 움직일 때 함께 옮길지다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Actor", DisplayName = "Attach To Base Component",
                   Help = "Remember the component each actor was placed on, so the actors move "
                          "with it in the editor.")
    bool attachToBase = true;
#endif
};

} // namespace rocks
