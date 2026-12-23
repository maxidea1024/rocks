#pragma once

#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Meta/Annotations.h>

namespace rocks {

// 관전 Pawn 이동이다(UE USpectatorPawnMovement — Docs/Design/EngineRuntime 34.7절). Floating
// 이동과 같고 감속 기본값이 더 크며(12000), ignoreTimeDilation이면 World 시간 배율을 무시한
// delta로 움직인다(느린 동작 중에도 관전 카메라는 제 속도).
//
// 사용 예:
//   auto move = GetWorld().AddComponent<SpectatorPawnMovement>(Handle());
//   GetWorld().With<SpectatorPawnMovement>(move.Value(), [](SpectatorPawnMovement& m) noexcept {
//       m.SetIgnoreTimeDilation(true);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Spectator Pawn Movement", HiddenInPicker)
class ROCKS_GAMEPLAY_API SpectatorPawnMovement : public FloatingPawnMovement {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 감속(SpectatorPawnMovement.cpp:13–23)이다.
    static constexpr double DefaultSpectatorDeceleration = 12000.0;

    explicit SpectatorPawnMovement(Allocator& allocator) noexcept;

    bool IgnoresTimeDilation() const noexcept {
        return ignoreTimeDilation_;
    }

    void SetIgnoreTimeDilation(bool ignore) noexcept {
        ignoreTimeDilation_ = ignore;
    }

protected:
    void OnTick(const TickContext& context) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "ignoreTimeDilation") bool ignoreTimeDilation_ = false;
};

} // namespace rocks
