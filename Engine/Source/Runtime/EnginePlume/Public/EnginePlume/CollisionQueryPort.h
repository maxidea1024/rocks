#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 스크립트가 World 물리 장면에 선을 쏘아 처음 막는 hit를 읽는 포트다(UE
// UNiagaraDataInterfaceCollisionQuery "CollisionQuery" — Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md). 멤버 핀은 "CollisionQuery"다. 함수는 CPU 둘이다(판 6).
// - PerformCollisionQuerySyncCPU: 행마다 그 자리에서 질의하고 hit 값(위치·법선·재질 마찰·반발·
//   표면 번호)을 돌려준다.
// - PerformCollisionQueryAsyncCPU: 행마다 질의를 쌓고 번호를 돌려준다. 지난 step에 받은 번호로 그
//   결과를 읽는다(한 step 늦음). 쌓은 질의는 그 World 프레임 끝이나 다음 앞 tick 가운데 먼저 오는
//   때에 돈다.
// 위치 입출력은 시뮬레이션 좌표(LWC tile 상대)다. CVar plume.collision.cpu_enabled가 0이면 동기
// 질의는 hit 없음이고 비동기 함수는 쌓지 않는다. 칸이 없다(UE도 없다). User 매개변수가 될 수 있다.
// GPU 함수는 PU9가 더한다.
//
// 사용 예(입자 갱신에서 속도 방향으로 질의해 hit면 위치를 옮김):
//   // 그래프: PerformCollisionQuerySyncCPU(CollisionQuery = port,
//   //         TraceStartWorld = Particles.Position,
//   //         TraceEndWorld = Particles.Position + Particles.Velocity * Engine.DeltaTime,
//   //         TraceChannel = WorldStatic)
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_ENGINEPLUME_API CollisionQueryPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit CollisionQueryPort(Allocator& allocator) noexcept;

    // 같은 class면 같다(칸이 없다 — UE Equals).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 복사할 칸이 없다(UE CopyToInternal). 오류: 없음(늘 성공).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
};

} // namespace rocks
