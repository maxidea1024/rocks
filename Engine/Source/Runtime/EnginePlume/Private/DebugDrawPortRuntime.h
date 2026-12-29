#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

struct DebugDrawPortInstanceData;

// DebugDrawPort 실행 객체다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.5–9.19.8절). 칸(overrideMaxLineInstances)의 사본을 가지고, 인스턴스 데이터
// (DebugDrawPortInstanceData)에 선·지속 도형·넘긴 선을 둔다.
// - 앞 tick: 선을 비우고 상한을 정한다.
// - VM: 즉시 함수(flag RequiresSerial)가 행마다 선을 더한다. 지속 함수는 아무것도 하지 않는다.
// - 뒤 tick: 지속 도형을 그리고, 모은 선을 World 좌표로 바꿔 World 디버그 선 공급자에 넘긴다.
// allocator는 인스턴스 데이터의 배열을 잡는 데 쓰고 이 객체보다 오래 산다(MakeRuntime은 모듈
// allocator — 시험이 실패 allocator를 넣는다).
class ROCKS_ENGINEPLUME_API DebugDrawPortRuntime final : public PlumePortRuntime {
public:
    DebugDrawPortRuntime(Allocator& allocator, uint32 overrideMaxLineInstances) noexcept;

    // 인스턴스 데이터를 만든다(늘 성공 — UE도 늘 참).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    // 공급자에서 이 인스턴스 선을 빼고 데이터를 없앤다.
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 선을 비우고 상한을 정한다(UE PerInstanceTick — 늘 거짓).
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 지속 도형을 그리고 선을 World 공급자에 넘긴다(UE PerInstanceTickPostSimulate — 늘 거짓).
    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override;
    // 함수 22개(판 6, 9.19.5절 결합 규칙)를 결합한다. 지속 함수는 CompilerTagKey 값으로 도형을
    // 등록한다. 오류: 모르는 함수·판·specifier·성분 수, 빈 key NotFound, 도형 key 할당 실패
    // OutOfMemory.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

private:
    Allocator* allocator_;
    uint32 overrideMaxLineInstances_;
};

} // namespace rocks
