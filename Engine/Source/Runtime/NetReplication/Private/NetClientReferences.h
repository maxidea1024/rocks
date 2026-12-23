#pragma once

#include "NetPartialReferences.h"
#include "NetTokenTable.h"

#include <Object/ObjectRegistry.h>

namespace rocks::net {

class NetClientReplication;

// 받는 쪽의 참조 변환이다. 상대가 보낸 번호와 내용을 믿지 않는다.
class NetClientReferences final : public NetPartialReferences {
public:
    NetClientReferences(const NetClientReplication& replication, ObjectRegistry& registry,
                        const ObjectAccessContext& access, uint32 maxObjects,
                        uint32 maxNewNames) noexcept;

    void ResetTokens() noexcept {
        tokens_.Clear();
    }

    // 이제 읽을 frame에서 객체 번호의 폭이다.
    void SetIndexBits(uint32 indexBits) noexcept {
        indexBits_ = indexBits;
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    NetObjectReference ReadObject(NetBitReader& reader) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;

private:
    Result<Guid> ReadId(NetBitReader& reader, NetTokenKind kind) noexcept;

    const NetClientReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetReceivedTokens tokens_;
    uint32 maxObjects_;
    uint32 indexBits_ = 0;
};

} // namespace rocks::net
