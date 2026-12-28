#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 스크립트가 World에 디버그 선 도형을 그리는 포트다(UE UNiagaraDataInterfaceDebugDraw "DebugDraw" —
// Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md). 멤버 핀은 "DebugDrawInterface"다.
// 함수는 22개다(판 6, CPU, 실험).
// - 즉시 함수 11개(DrawLine·DrawRectangle·DrawCircle·DrawBox·DrawSphere·DrawCylinder·DrawCone·
//   DrawTorus·DrawCoordinateSystem·DrawGrid2D·DrawGrid3D): Execute가 참인 행마다 도형을 그린다.
// - 지속 함수 11개(이름 끝 Persistent): VM에서는 아무것도 하지 않는다. specifier Identifier로 이름
//   붙인 컴파일 태그 값을 tick 뒤에 읽어 도형 하나를 그린다.
// 선은 시뮬레이션 뒤 tick에 World 디버그 그리기 공급자로 넘어가 다음 뒤 tick까지 보인다(일시정지
// 중에도). CVar plume.debug_draw.enabled가 0이면 그리지 않는다. Release 게임 빌드(디버그 그리기
// 없음)에서는 결합만 하고 그리지 않는다. User 매개변수가 될 수 있다.
//
// 사용 예(입자 갱신에서 입자마다 위치에 상자):
//   port.overrideMaxLineInstances = 4096;
//   // 그래프: DrawBox(DebugDrawInterface = port, Center = Particles.Position)
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_ENGINEPLUME_API DebugDrawPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit DebugDrawPort(Allocator& allocator) noexcept;

    // 칸이 같은가(UE Equals).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 칸을 복사한다(UE CopyToInternal). 오류: 없음(늘 성공).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 칸의 사본을 가진 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    // 인스턴스 하나가 tick마다 그릴 선의 상한이다(0이면 상한 없음 — UE OverrideMaxLineInstances).
    // 넘는 선은 메시지 없이 버린다.
    ROCKS_PROPERTY() uint32 overrideMaxLineInstances = 0;
};

} // namespace rocks
