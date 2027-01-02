#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Placement/FoliagePlacementRules.h>
#include <FoliageTools/Placement/FoliageReapplyRules.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <FoliageTools/Surface/FoliageNormalSampling.h>
#include <Object/SoftObjectRef.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class FoliageTypeActor;
class World;

// 칠할 식생 한 종류다(Docs/Design/Foliage 9.7절). 타입 에셋과 그 메시에서 놓는 데 필요한 값을 모두
// 복사하므로 획 도중에 에셋이 바뀌거나 내려가도 된다. 고른 종류마다 하나를 만들어 획들이 나눠 쓰고,
// 에셋을 고치면 다시 만든다.
//
// 사용 예:
//   auto grass = FoliagePaintType::Capture(world, grassRef, *grassAsset);
//   if (!grass) { return; } // 아직 읽는 중이거나 값이 틀리다
//   auto painted = stroke.Paint(grass.Value(), brush);
//
// 스레드: Capture는 World의 게임 스레드에서 부른다. 만든 뒤에는 바뀌지 않는다.
class ROCKS_FOLIAGETOOLS_API FoliagePaintType {
public:
    // source는 type이 가리키는 에셋의 편집하는 판이다. 놓는 규칙은 편집 전용이라 쿠킹한 판에 없다.
    // 메시의 크기와 밑동은 이 World의 에셋 관리자가 읽어 둔 쿠킹한 판에서 잰다. 읽기 시작하지는
    // 않는다. 정점이 메모리에 없으면 Warning을 남기고 밑동을 메시의 상자로 잰다. 오류: 빈 참조
    // InvalidArgument, 에셋 관리자가 없는 World DependencyFailed, 아직 읽지 않음 NotReady, 정적
    // 메시 식생이 아님 TypeMismatch, 메시가 없음 NotFound, FoliagePlacementRules::Capture의 오류,
    // 할당 실패.
    static Result<FoliagePaintType> Capture(World& world, const SoftObjectRef<FoliageType>& type,
                                            const FoliageType& source) noexcept;

    // Actor를 놓는 종류다. shape는 FoliageActorProbe가 잰 Actor의 모양이다. 오류: 빈 참조
    // InvalidArgument, 빈 클래스나 등록되지 않은 클래스(ClassRef::Resolve의 오류),
    // FoliagePlacementRules::Capture의 오류, 할당 실패.
    //
    // 사용 예:
    //   auto shape = probe.Measure();
    //   if (!shape) { return; } // NotReady면 다음에 다시 묻는다
    //   auto bush = FoliagePaintType::CaptureActor(world, bushRef, *bushAsset, shape.Value());
    static Result<FoliagePaintType> CaptureActor(World& world,
                                                 const SoftObjectRef<FoliageType>& type,
                                                 const FoliageTypeActor& source,
                                                 const FoliageFitShape& shape) noexcept;

    // 모양을 재지 않고 규칙만 읽는다. 메시가 메모리에 없어도 된다. 이미 놓은 식생의 기울기를 다시
    // 맞출 때 쓴다. 겹침을 보거나 새로 놓는 데는 쓰지 않는다. 둘레의 법선을 섞는 종류는 밑동의
    // 반지름을 몰라 발밑의 법선만 본다. 오류: 빈 참조 InvalidArgument,
    // FoliagePlacementRules::Capture의 오류, 할당 실패.
    static Result<FoliagePaintType> CaptureWithoutShape(const SoftObjectRef<FoliageType>& type,
                                                        const FoliageType& source) noexcept;

    FoliagePaintType(FoliagePaintType&&) noexcept = default;
    FoliagePaintType& operator=(FoliagePaintType&&) noexcept = default;
    FoliagePaintType(const FoliagePaintType&) = delete;
    FoliagePaintType& operator=(const FoliagePaintType&) = delete;

    const SoftObjectRef<FoliageType>& Type() const noexcept {
        return type_;
    }

    const FoliagePlacementRules& Rules() const noexcept {
        return rules_;
    }

    // 다시 적용할 항목이다.
    const FoliageReapplyRules& Reapply() const noexcept {
        return reapply_;
    }

    const FoliageFitShape& Shape() const noexcept {
        return shape_;
    }

    // 놓은 자리가 다른 물체와 겹치거나 허공에 걸치는지 보는 종류인지다.
    bool ChecksCollision() const noexcept {
        return checksCollision_;
    }

    // 닿은 곳 둘레의 법선을 섞는 종류인지와 그 값이다.
    bool AveragesNormal() const noexcept {
        return averagesNormal_;
    }

    const FoliageNormalSampling& NormalSampling() const noexcept {
        return normalSampling_;
    }

    // 놓을 Actor의 클래스다. Actor를 놓지 않는 종류면 0이다.
    TypeId ActorClass() const noexcept {
        return actorClass_;
    }

    // 놓은 식생이 바닥을 기억하는지다(FoliageTypeActor::attachToBase).
    bool KeepsBase() const noexcept {
        return keepsBase_;
    }

private:
    void SetShape(const FoliageFitShape& shape, const FoliageType& source) noexcept;

    explicit FoliagePaintType(FoliagePlacementRules&& rules) noexcept;

    SoftObjectRef<FoliageType> type_;
    FoliagePlacementRules rules_;
    FoliageReapplyRules reapply_;
    FoliageFitShape shape_;
    FoliageNormalSampling normalSampling_;
    bool checksCollision_ = false;
    bool averagesNormal_ = false;
    TypeId actorClass_{};
    bool keepsBase_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
