#pragma once

#include "ChannelPortSettings.h"

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Atomics.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// ChannelReadPort의 실행 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.6절 — UE UNiagaraDataInterfaceDataChannelRead
// InitPerInstanceData·PerInstanceTick·GetVMExternalFunction). 칸 사본을 갖고 인스턴스 데이터는
// ChannelReadPortInstanceData다.
//
// 스레드: 묶음 소유 스레드(게임 스레드)에서 부른다. Consume은 RequiresSerial이라 한 스레드다.
class ChannelReadPortRuntime final : public PlumePortRuntime {
public:
    ChannelReadPortRuntime(Allocator& allocator, const ChannelReadPortSettings& settings) noexcept;

    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;
    PlumePortTickGroups TickGroups(const void* data) const noexcept override;

    const ChannelReadPortSettings& Settings() const noexcept {
        return settings_;
    }

    bool TakeFirstWarning(uint32 kind) const noexcept;

private:
    Allocator* allocator_;
    ChannelReadPortSettings settings_;
    mutable platform::Atomic<uint32> warned_{0};
};

} // namespace rocks
