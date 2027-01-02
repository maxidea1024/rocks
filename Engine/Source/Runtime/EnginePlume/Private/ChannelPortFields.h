#pragma once

#include <EnginePlume/PlumeChannelAccessContext.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeChannel.h>

// 효과 채널 포트 두 class가 같이 쓰는 칸 비교·복사다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5·12.15.6절).
namespace rocks::channel_port_fields {

inline bool SameContext(const PlumeChannelAccessContext& a,
                        const PlumeChannelAccessContext& b) noexcept {
    return a.owner.Handle() == b.owner.Handle() && a.location == b.location &&
           a.overrideLocation == b.overrideLocation;
}

inline void CopyContext(const PlumeChannelAccessContext& from,
                        PlumeChannelAccessContext& to) noexcept {
    to.owner = from.owner;
    to.location = from.location;
    to.overrideLocation = from.overrideLocation;
}

// channel이 비지 않았으면 out에 붙인다(시스템 쿠킹 Hard 의존).
Result<void> CollectChannel(const SoftObjectRef<PlumeChannel>& channel,
                            Array<SoftObjectRef<Object>>& out) noexcept;

} // namespace rocks::channel_port_fields
