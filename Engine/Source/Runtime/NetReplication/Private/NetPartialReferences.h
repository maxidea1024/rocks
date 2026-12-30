#pragma once

#include <NetReplication/NetReferenceCodec.h>

namespace rocks::net {

// 한 방향이나 한 용도로만 쓰는 codec의 바탕이다. 쓰지 않는 함수가 불리면 Fatal이다.
class ROCKS_NETREPLICATION_API NetPartialReferences : public NetReferenceCodec {
public:
    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    bool HasObject(const NetObjectReference& reference) noexcept override;
    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    Result<void> CheckName(Name name) noexcept override;
    void WriteName(NetBitWriter& writer, Name name) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;
    Result<void> CheckClass(TypeId type, TypeId base) noexcept override;
    // 상태에 든 이름은 모두 이 표가 낸 것이므로 언제나 있다(없으면 Fatal).
    NameLease TextOf(Name name) noexcept override;

protected:
    explicit NetPartialReferences(NamePool* names) noexcept : names_(names) {
    }

    NamePool* names_;
};

} // namespace rocks::net
