#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <Plume/PlumeChannelData.h>
#include <Plume/PlumeChannelLayout.h>

namespace rocks {

class World;

// 채널 처리기다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.6절 —
// UE UNiagaraDataChannelHandler). 문맥으로 자료 덩어리를 고른다. Global은 하나, Islands·
// GameplayBurst(PU11b2·b3)는 섬·칸마다 하나다. 자료 번호는 처리기가 사는 동안 바뀌지 않는다.
class PlumeChannelHandler {
public:
    virtual ~PlumeChannelHandler() = default;

    // context의 자료 번호다. create가 거짓이고 없으면 NotFound다. 오류: 할당 실패.
    virtual Result<uint32> FindData(World& world, const PlumeChannelAccessContext& context,
                                    bool create) noexcept = 0;
    virtual uint32 DataCount() const noexcept = 0;
    virtual PlumeChannelData& DataAt(uint32 index) noexcept = 0;
};

// 월드 하나에 자료 하나인 처리기다(UE UNiagaraDataChannelHandler_Global).
class PlumeChannelGlobalHandler final : public PlumeChannelHandler {
public:
    PlumeChannelGlobalHandler(Allocator& allocator,
                              SharedPtr<const PlumeChannelLayout> layout) noexcept
        : data_(allocator, Move(layout)) {
    }

    Result<uint32> FindData(World&, const PlumeChannelAccessContext&, bool) noexcept override {
        return Result<uint32>::Success(0);
    }

    uint32 DataCount() const noexcept override {
        return 1;
    }

    PlumeChannelData& DataAt(uint32) noexcept override {
        return data_;
    }

private:
    PlumeChannelData data_;
};

} // namespace rocks
