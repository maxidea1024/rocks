#pragma once

#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Movement/NavMovementComponent.h>

namespace rocks {

// Pawn을 움직이는 이동의 기반이다(UE UPawnMovementComponent — abstract, Docs/Design/EngineRuntime
// 34.7절). 갱신 대상은 Pawn이 소유한 컴포넌트여야 하고, 이동 입력은 소유 Pawn에 쌓였다가 파생
// Tick이 소비한다. 그 자체로는 움직이지 않는다(FloatingPawnMovement 등이 움직인다).
//
// 사용 예(파생 Tick):
//   const Vec3d input = ConsumeInputVector();   // 이번 프레임 입력, 단위 벡터가 최대 세기
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API PawnMovementComponent : public NavMovementComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PawnMovementComponent(Allocator& allocator) noexcept;

    // 대상의 소유가 Pawn인지 확인한 뒤 바꾼다(UE SetUpdatedComponent —
    // PawnMovementComponent.cpp:18). 오류: 소유가 Pawn이 아님(TypeMismatch — UE는 ensure 뒤 무시,
    // ERD87), 그 밖은 기반과 같다.
    Result<void> SetUpdatedComponent(ObjectHandle component) noexcept override;

    // 갱신 대상을 소유한 Pawn이다(대상이 없으면 null — UE PawnOwner).
    ObjectHandle PawnOwner() const noexcept {
        return pawnOwner_;
    }

    // 소유 Pawn의 Controller다(없으면 null — UE GetController).
    ObjectHandle ControllerHandle() const noexcept;

    // 소유 Pawn에 이동 입력을 더한다(UE AddInputVector — Pawn이 없으면 무시). force가 아니면
    // Controller가 무시할 때 버린다.
    void AddInputVector(const Vec3d& worldAccel, bool force = false) noexcept;

    // 소유 Pawn의 쌓인 입력·마지막 소비 입력이다(Pawn이 없으면 0).
    Vec3d PendingInputVector() const noexcept;
    Vec3d LastInputVector() const noexcept;

    // 소유 Pawn의 입력을 소비한다(UE ConsumeInputVector — Pawn이 없으면 0).
    Vec3d ConsumeInputVector() noexcept;

    // 대상·Pawn이 있으면 Pawn의 값, 없으면 참이다(UE IsMoveInputIgnored — 이동할 것이 없다).
    bool IsMoveInputIgnored() const noexcept;

    // 경로 추종 입력을 Pawn 이동 입력으로 더한다(UE RequestPathMove — force 거짓).
    void RequestPathMove(const Vec3d& moveInput) noexcept override;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    ROCKS_NATIVE() ObjectHandle pawnOwner_;
    // Pawn이 아닌 소유 경고를 이미 냈는지다(자동 등록 재시도마다 반복하지 않는다).
    ROCKS_NATIVE() bool warnedNonPawnOwner_ = false;
};

} // namespace rocks
