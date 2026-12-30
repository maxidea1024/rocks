#pragma once

#include "StaticMeshPortSettings.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

class AssetManager;
class World;
struct StaticMeshPortFound;
struct StaticMeshPortInstanceData;

// StaticMeshPort 실행 객체다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4·
// 9.20.5절). 칸 사본(StaticMeshPortSettings)을 가지고, 인스턴스
// 데이터(StaticMeshPortInstanceData)에 찾은 메시의 lease·LOD 정점 창·섹션·소켓·변환을 둔다. 앞
// tick이 다시 만들기를 판단하고 변환을 다시 읽는다. 읽기 함수는 worker가 동시에 불러도 된다.
// SetInstanceIndex만 flag RequiresSerial이다. allocator는 인스턴스 데이터의 배열을 잡는 데 쓰고 이
// 객체보다 오래 산다(MakeRuntime은 모듈 allocator).
class ROCKS_ENGINEPLUME_API StaticMeshPortRuntime final : public PlumePortRuntime {
public:
    StaticMeshPortRuntime(Allocator& allocator, StaticMeshPortSettings settings) noexcept;

    // 메시를 찾아 lease·LOD·섹션·소켓·bounds·변환을 채운다(9.20.5절 초기화). 메시가 없어도
    // 성공한다(함수는 기본값). 오류: CVar plume.static_mesh.fail_data_interface(Unsupported), 소켓
    // 65535개 초과(CapacityExceeded), 할당 실패.
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 다시 만들기 판단과 변환 갱신이다(9.20.5절 tick). 참이면 다시 만들기 요청이다.
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 판 4 함수(UV 찾기 제외 — PU8g3c)를 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

private:
    // 요청 LOD(User 매개변수 또는 lodIndex)다.
    int32 RequestedLod(const StaticMeshPortInstanceData& state) const noexcept;
    // 찾은 메시를 붙잡고 검사해 칸을 채운다(9.20.4절 상주·메시 검사). 오류는 초기화 실패다.
    Result<void> OpenMesh(StaticMeshPortInstanceData& state,
                          const PlumePortInstanceContext& context) const noexcept;
    // 상주하지 않은 메시의 로드를 요청한다(9.20.4절 "상주하지 않음").
    void RequestLoad(StaticMeshPortInstanceData& state) const noexcept;

    Allocator* allocator_;
    StaticMeshPortSettings settings_;
};

} // namespace rocks
