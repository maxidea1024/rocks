#include <EnginePlume/ChannelWritePort.h>

#include "ChannelPortFields.h"
#include "ChannelPortSettings.h"
#include "ChannelWritePortRuntime.h"
#include "EnginePlumeAllocator.h"
#include "PlumePortFieldCopy.h"

#include <Core/Move.h>

// ChannelWritePort다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.5절 — UE UNiagaraDataInterfaceDataChannelWrite Equals·CopyToInternal: 모든 칸).
namespace rocks {

namespace channel_port_fields {

Result<void> CollectChannel(const SoftObjectRef<PlumeChannel>& channel,
                            Array<SoftObjectRef<Object>>& out) noexcept {
    if (channel.IsNull()) {
        return Result<void>::Success();
    }

    SoftObjectRef<Object> value(out.GetAllocator());
    if (auto assigned = value.TryAssign(channel.asset, channel.objectPath.View()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(value));
}

} // namespace channel_port_fields

ChannelWritePort::ChannelWritePort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator), channel(allocator) {
}

bool ChannelWritePort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const ChannelWritePort&>(other);
    return port.allocationMode == allocationMode && port.allocationCount == allocationCount &&
           port.publishToGame == publishToGame && port.publishToCpu == publishToCpu &&
           port.publishToGpu == publishToGpu &&
           port.updateDestinationDataEveryTick == updateDestinationDataEveryTick &&
           port.onlyWriteOnceOnSubticks == onlyWriteOnceOnSubticks &&
           plume_port_fields::SameRef(port.channel, channel) &&
           channel_port_fields::SameContext(port.accessContext, accessContext);
}

Result<void> ChannelWritePort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<ChannelWritePort&>(destination);
    if (auto copied = port.channel.TryAssign(channel); !copied) {
        return copied;
    }

    port.allocationMode = allocationMode;
    port.allocationCount = allocationCount;
    port.publishToGame = publishToGame;
    port.publishToCpu = publishToCpu;
    port.publishToGpu = publishToGpu;
    port.updateDestinationDataEveryTick = updateDestinationDataEveryTick;
    port.onlyWriteOnceOnSubticks = onlyWriteOnceOnSubticks;
    channel_port_fields::CopyContext(accessContext, port.accessContext);
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
ChannelWritePort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    ChannelWritePortSettings settings;
    settings.allocationMode = allocationMode;
    settings.allocationCount = allocationCount;
    settings.visibility = PlumeChannelVisibility::None;
    if (publishToGame) {
        settings.visibility = settings.visibility | PlumeChannelVisibility::Game;
    }

    if (publishToCpu) {
        settings.visibility = settings.visibility | PlumeChannelVisibility::Cpu;
    }

    if (publishToGpu) {
        settings.visibility = settings.visibility | PlumeChannelVisibility::Gpu;
    }

    settings.updateDestinationDataEveryTick = updateDestinationDataEveryTick;
    settings.onlyWriteOnceOnSubticks = onlyWriteOnceOnSubticks;
    settings.channel = channel.asset;
    settings.location = accessContext.location;
    settings.overrideLocation = accessContext.overrideLocation;
    Allocator& allocator = detail::EnginePlumeAllocator();
    auto made = UniquePtr<ChannelWritePortRuntime>::TryMake(allocator, allocator, settings);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

Result<void>
ChannelWritePort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    return channel_port_fields::CollectChannel(channel, out);
}

} // namespace rocks
