#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

class PlumeWorldSubsystem;
struct CameraPortInstanceData;

// CameraPort 실행
// 객체다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.3–9.18.6절). 두 칸의
// 사본을 가지고, 인스턴스 데이터(CameraPortInstanceData)에 카메라 값과 거리 배열을 둔다.
// tick(시뮬레이션 앞)이 지난 프레임 거리를 정렬하고 카메라를 읽는다. 읽기 함수는 worker가 동시에
// 불러도 된다. CalculateParticleDistancesCPU는 flag RequiresSerial이다(거리 배열에 넣는다).
// allocator는 인스턴스 데이터의 배열을 잡는 데 쓰고 이 객체보다 오래 산다(MakeRuntime은 모듈
// allocator — 시험이 실패 allocator를 넣는다).
class ROCKS_ENGINEPLUME_API CameraPortRuntime final : public PlumePortRuntime {
public:
    CameraPortRuntime(Allocator& allocator, int32 playerControllerIndex,
                      bool requireCurrentFrameData) noexcept;

    // 인스턴스 데이터를 만든다(늘 성공 — UE도 늘 참).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    // 거리 배열을 놓는다.
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 지난 프레임 거리를 정렬해 순위 표를 만들고 카메라 값을 채운다(9.18.3절 — 늘 거짓).
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 함수 다섯(판 6, specifier 없음, 9.18.2절 성분 수)을 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;
    // requireCurrentFrameData면 LateUpdate(2) 이상, 아니면 제한 없음이다(9.18.6절).
    PlumePortTickGroups TickGroups(const void* data) const noexcept override;

private:
    // local player 카메라를 읽는다(9.18.4절 2). 읽었으면 참이다. CameraDirector가 없으면 경고 뒤
    // 거짓이다.
    bool ReadPlayerCamera(CameraPortInstanceData& state, const PlumeWorldSubsystem& plume,
                          const Vec3d& tileOrigin) const noexcept;

    Allocator* allocator_;
    int32 playerControllerIndex_;
    bool requireCurrentFrameData_;
};

} // namespace rocks
