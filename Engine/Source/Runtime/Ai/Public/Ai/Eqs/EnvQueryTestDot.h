#pragma once

#include <Ai/Eqs/EnvDirection.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Meta/Annotations.h>

namespace rocks {

// 두 방향의 내적 시험이다(UE UEnvQueryTest_Dot — Docs/Design/AiRuntime 11.11절). 방향은
// EnvDirection이고 Item context를 쓰면 item마다 다시 모은다. 위치 item(VectorBase)만 받고 비용은
// Low다. NaN 내적은 0이다.
//
// 사용 예(querier가 item을 바라보는 정도):
//   dot.lineA.mode = EnvDirectionMode::Rotation;   // querier 회전(기본)
//   dot.lineB.lineTo = TypeIdOf<EnvQueryContextItem>();
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestDot final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestDot(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // 첫 선이다(UE LineA, 기본 Rotation·Querier).
    ROCKS_PROPERTY(Edit, Category = "Dot", Help = "First line of the test.")
    EnvDirection lineA;
    // 둘째 선이다(UE LineB, 기본 TwoPoints Querier → Item).
    ROCKS_PROPERTY(Edit, Category = "Dot", Help = "Second line of the test.")
    EnvDirection lineB;
    // 내적 종류다(UE TestMode, 기본 Dot3D).
    ROCKS_PROPERTY(Edit, Category = "Dot", Help = "3D dot product or XY heading dot product.")
    EnvTestDotMode testMode = EnvTestDotMode::Dot3D;
    // 내적의 절대값을 쓴다(UE bAbsoluteValue — 옆쪽일수록 0).
    ROCKS_PROPERTY(Edit, Category = "Dot", Help = "Use the absolute value of the dot product.")
    bool absoluteValue = false;
};

} // namespace rocks
