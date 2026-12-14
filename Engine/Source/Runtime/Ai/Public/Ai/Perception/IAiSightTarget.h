#pragma once

#include <Ai/Perception/AiCanBeSeenFromContext.h>
#include <Ai/Perception/AiSightVisibility.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// sight 감각이 대상을 보는 방법을 스스로 정하는 Actor·Component다(UE IAISightTargetInterface —
// Docs/Design/AiRuntime 9.14절). 대상 Actor의 component 중 처음 구현한 것, 없으면 Actor 자신이
// 판정한다. 구현이 없으면 sight가 눈에서 대상 위치로 line trace한다.
//
// 사용 예(구현 — 머리와 몸 두 점을 본다):
//   AiSightVisibility CanBeSeenFrom(World& world, const AiCanBeSeenFromContext& context,
//                                   Vec3d& seen, int32& traces, float& strength,
//                                   int32* userData) const noexcept override {
//       ...                        // trace마다 ++traces
//       seen = headLocation;
//       strength = 1.0f;
//       return AiSightVisibility::Visible;
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_AI_API IAiSightTarget {
    ROCKS_GENERATED_BODY()

public:
    // context의 눈에서 보이는지다(UE CanBeSeenFrom). seenLocation에 처음 보인 점(무효면 sight가
    // 마지막 본 위치를 쓴다), losChecks에 한 trace 수(sight 예산에 더한다), strength에 감지 세기를
    // 쓴다. userData는 질의마다 남는 값이다(null일 수 있다).
    virtual AiSightVisibility CanBeSeenFrom(World& world, const AiCanBeSeenFromContext& context,
                                            Vec3d& seenLocation, int32& losChecks, float& strength,
                                            int32* userData) const noexcept = 0;

protected:
    ~IAiSightTarget() = default;
};

} // namespace rocks
