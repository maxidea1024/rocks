#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 로컬 플레이어 카메라 값을 읽고, 카메라에서 가까운 입자를 고르는 포트다(UE
// UNiagaraDataInterfaceCamera "Camera Query" — Docs/Design/Plume/09-DataPorts/
// 09.18-Pu8g1CameraPort.ko.md). 멤버 핀은 "Camera interface"다. 함수는 다섯이다(판 6, CPU).
// - GetFieldOfView: 화각(수평 도).
// - GetCameraPropertiesCPU/GPU: 위치(시뮬레이션 위치)·Forward·Up·Right·Viewport Size(pixel)·Near
// Clip
//   Plane(cm).
// - CalculateParticleDistancesCPU: 입자(ID·위치)의 카메라 거리를 잰다(exec 핀, 한 스레드).
// - QueryClosestParticlesCPU: 지난 프레임에 잰 입자 가운데 가까운 n개에 드는지를 낸다.
// - GetSplitscreenInfo: 분할 화면 배치(PlumeSplitScreenType).
// 카메라는 인스턴스의 World(PlumeWorldSubsystem 효과)에서 local player 번호
// playerControllerIndex의 CameraDirector를 읽는다. 없으면 편집기 시점, 그것도 없으면 0이고
// Warning을 초기화마다 한 번 남긴다. User 매개변수가 될 수 있다.
//
// 사용 예(입자 갱신에서 카메라를 향한 방향):
//   port.playerControllerIndex = 0;
//   // 그래프: GetCameraPropertiesCPU/GPU(Camera interface = port) → Camera Position World
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_ENGINEPLUME_API CameraPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit CameraPort(Allocator& allocator) noexcept;

    // 두 칸이 같은가(UE Equals).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 두 칸을 복사한다(UE CopyToInternal). 오류: 없음(늘 성공).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 두 칸의 사본을 가진 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    // 읽을 local player 번호다(0부터 — local player와 이은 PlayerController만 센다, UE
    // PlayerControllerIndex).
    ROCKS_PROPERTY() int32 playerControllerIndex = 0;
    // 참이면 이번 프레임 카메라 갱신 뒤(LateUpdate phase 이상)에 돈다(UE bRequireCurrentFrameData).
    ROCKS_PROPERTY() bool requireCurrentFrameData = true;
};

} // namespace rocks
