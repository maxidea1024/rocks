#pragma once

#include <NetReplication/NetPartialReferences.h>
#include "NetPlacedNames.h"

namespace rocks::net {

// 상태의 합을 낼 때 쓴다(net.debug.checksum). 토큰 번호는 상대가 아는지에 따라 bit가 달라지므로
// 쓰지 않는다. 이름은 NameKey 12 byte, 에셋과 클래스는 128 bit다. 배치 참조는 두 쪽의 번호가
// 다르므로 이름으로 더한다. 상태를 글로 적을 때도 쓴다.
class NetSumReferences : public NetPartialReferences {
public:
    NetSumReferences(NamePool* names, const NetPlacedNames& placed) noexcept
        : NetPartialReferences(names), placed_(placed) {
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    void WriteName(NetBitWriter& writer, Name name) noexcept override;
    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override;
    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override;

private:
    const NetPlacedNames& placed_;
};

} // namespace rocks::net
