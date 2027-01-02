#include <EnginePlume/ChannelReadPort.h>

#include "ChannelPortFields.h"
#include "ChannelPortSettings.h"
#include "ChannelReadPortRuntime.h"
#include "EnginePlumeAllocator.h"
#include "PlumePortFieldCopy.h"

#include <Core/Move.h>

// ChannelReadPort다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.6절 — UE UNiagaraDataInterfaceDataChannelRead Equals·CopyToInternal: 모든 칸).
namespace rocks {

ChannelReadPort::ChannelReadPort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator), channel(allocator) {
}

bool ChannelReadPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const ChannelReadPort&>(other);
    return plume_port_fields::SameRef(port.channel, channel) &&
           channel_port_fields::SameContext(port.accessContext, accessContext) &&
           port.autoLinkToSpawningChannel == autoLinkToSpawningChannel &&
           port.readCurrentFrame == readCurrentFrame &&
           port.updateSourceDataEveryTick == updateSourceDataEveryTick &&
           port.overrideSpawnGroupToChannelIndex == overrideSpawnGroupToChannelIndex &&
           port.onlySpawnOnceOnSubticks == onlySpawnOnceOnSubticks;
}

Result<void> ChannelReadPort::CopyToInternal(const PlumePortCopyTarget& target,
                                             PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<ChannelReadPort&>(destination);
    if (auto copied = port.channel.TryAssign(channel); !copied) {
        return copied;
    }

    channel_port_fields::CopyContext(accessContext, port.accessContext);
    port.autoLinkToSpawningChannel = autoLinkToSpawningChannel;
    port.readCurrentFrame = readCurrentFrame;
    port.updateSourceDataEveryTick = updateSourceDataEveryTick;
    port.overrideSpawnGroupToChannelIndex = overrideSpawnGroupToChannelIndex;
    port.onlySpawnOnceOnSubticks = onlySpawnOnceOnSubticks;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
ChannelReadPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    ChannelReadPortSettings settings;
    settings.channel = channel.asset;
    settings.location = accessContext.location;
    settings.overrideLocation = accessContext.overrideLocation;
    settings.autoLinkToSpawningChannel = autoLinkToSpawningChannel;
    settings.readCurrentFrame = readCurrentFrame;
    settings.updateSourceDataEveryTick = updateSourceDataEveryTick;
    settings.overrideSpawnGroupToChannelIndex = overrideSpawnGroupToChannelIndex;
    settings.onlySpawnOnceOnSubticks = onlySpawnOnceOnSubticks;
    Allocator& allocator = detail::EnginePlumeAllocator();
    auto made = UniquePtr<ChannelReadPortRuntime>::TryMake(allocator, allocator, settings);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

Result<void>
ChannelReadPort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    return channel_port_fields::CollectChannel(channel, out);
}

} // namespace rocks
