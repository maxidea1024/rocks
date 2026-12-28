#pragma once

#include "NetPartialReferences.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetPlacedDirectory.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

struct NetToken;
class NetClientReferences;
class NetClientReplication;
class NetServerReplication;

// 번호 없이 내용을 싣는 참조 변환이다(Docs/Design/GameNetworking 8.15·8.16절). 이름은 글자,
// 에셋과 클래스는 ID다. 객체는 복제가 매긴 번호로, 번호가 없으면 레벨에 저장된 이름으로 가리킨다.
//
// 사용 예:
//   references.Begin(&stats);
//   arguments.TryCapture(rpc, values, {.references = &references}, failed);
//   arguments.Write(writer, {.references = &references});
class NetRpcLiteralReferences : public NetPartialReferences {
public:
    // 호출 하나를 시작한다. 앞의 것의 상태는 이제 쓰지 못한다.
    void Begin(NetStatBlock* stats) noexcept {
        placed_.Clear();
        stats_ = stats;
    }

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    Result<void> CheckName(Name name) noexcept override;
    void WriteName(NetBitWriter& writer, Name name) noexcept override;
    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override;
    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override;

protected:
    // receivers는 null을 받을 쪽이다("The server gets").
    NetRpcLiteralReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                            NetPlacedDirectory* directory, StringView receivers) noexcept;

    // 복제가 매긴 번호다. 없으면 null이다.
    virtual NetObjectReference NumberOf(ObjectHandle object) const noexcept = 0;
    virtual uint32 IndexBits() const noexcept = 0;

private:
    // 상대에 없는 객체다. 타입마다 한 번 알린다.
    void NoteMissing(ObjectHandle object) noexcept;
    static void WriteId(NetBitWriter& writer, const NetToken& token) noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* directory_;
    StringView receivers_;
    NetStatBlock* stats_ = nullptr;
    // NetObjectReference::part - 1의 이름이다.
    Array<NetPlacedName> placed_;
    HashSet<TypeId> warned_;
};

// 클라이언트가 보내는 RPC의 것이다.
class NetRpcSendReferences final : public NetRpcLiteralReferences {
public:
    NetRpcSendReferences(const NetClientReplication& replication, ObjectRegistry& registry,
                         const ObjectAccessContext& access, NetPlacedDirectory* directory) noexcept;

private:
    NetObjectReference NumberOf(ObjectHandle object) const noexcept override;
    uint32 IndexBits() const noexcept override;

    const NetClientReplication* replication_;
};

// 서버가 보내는 RPC의 것이다. 연결과 무관하므로 한 번 쓴 bit를 모든 연결에 보낸다(NWD125). 객체의
// 번호는 받을 연결이 그것을 아는지 가리지 않고 싣는다. 모르면 받는 쪽이 null로 푼다.
class NetRpcSharedReferences final : public NetRpcLiteralReferences {
public:
    NetRpcSharedReferences(const NetServerReplication& replication, ObjectRegistry& registry,
                           const ObjectAccessContext& access,
                           NetPlacedDirectory* directory) noexcept;

private:
    NetObjectReference NumberOf(ObjectHandle object) const noexcept override;
    uint32 IndexBits() const noexcept override;

    const NetServerReplication* replication_;
};

// 클라이언트가 보낸 RPC 인자의 참조 변환이다. 보낸 연결이 아는 객체만 푼다. 풀지 못한 것이 하나라도
// 있으면 그 RPC를 부르지 않는다. 그것은 위반이 아니다. 두 쪽이 본 것이 다를 수 있다.
//
// 사용 예:
//   references.Begin(connection, placed);
//   auto read = arguments.TryRead(rpc, reader, {.references = &references});
//   if (references.HasUnresolved()) { /* arg_unresolved. 읽기에 실패했어도 그렇다 */ }
//   ...
//   references.Begin(connection, placed); // 읽을 때 채운 것이다
//   arguments.Store(call, {.references = &references});
class NetRpcReceivedReferences final : public NetPartialReferences {
public:
    NetRpcReceivedReferences(const NetServerReplication& replication, ObjectRegistry& registry,
                             const ObjectAccessContext& access,
                             NetPlacedDirectory* directory) noexcept;

    // placed는 이 호출의 상태와 함께 두는, 레벨의 객체의 이름이다.
    void Begin(uint32 connection, Array<NetPlacedName>& placed) noexcept {
        connection_ = connection;
        placed_ = &placed;
        unresolved_ = false;
    }

    bool HasUnresolved() const noexcept {
        return unresolved_;
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override;
    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;
    Result<void> CheckClass(TypeId type, TypeId base) noexcept override;

private:
    // 이 연결이 아는 객체의 부분인지다.
    bool Knows(const NetObjectReference& reference) const noexcept;
    // 레벨에 저장된 이름으로 온 것이다. 이 연결이 닿을 수 없으면 null이다. 오류: OutOfMemory.
    Result<NetObjectReference> Resolve(const NetPlacedName& name) noexcept;

    const NetServerReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* directory_;
    Array<NetPlacedName>* placed_ = nullptr;
    uint32 connection_ = 0;
    bool unresolved_ = false;
};

// 서버가 보낸 RPC 인자의 참조 변환이다. 풀지 못한 것은 필드처럼 null로 두고 호출은 돈다(8.15절).
//
// 사용 예:
//   references.Begin(placed);
//   auto read = arguments.TryRead(rpc, reader, {.references = &references});
//   ...
//   references.Begin(placed); // 읽을 때 채운 것이다
//   arguments.Store(call, {.references = &references});
//   if (references.HasUnresolved()) { /* unresolved_arg를 센다 */ }
class NetRpcInboxReferences final : public NetPartialReferences {
public:
    // 이름을 이름 표에 넣는 상한은 필드와 함께 센다.
    NetRpcInboxReferences(const NetClientReplication& replication, NetClientReferences& fields,
                          ObjectRegistry& registry, const ObjectAccessContext& access,
                          NetPlacedDirectory* directory, uint32 maxObjects) noexcept;

    // placed는 이 호출의 상태와 함께 두는, 레벨의 객체의 이름이다.
    void Begin(Array<NetPlacedName>& placed) noexcept {
        placed_ = &placed;
        unresolved_ = false;
    }

    bool HasUnresolved() const noexcept {
        return unresolved_;
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override;
    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    Result<Name> ReadName(NetBitReader& reader) noexcept override;
    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override;
    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override;
    Result<void> CheckClass(TypeId type, TypeId base) noexcept override;

private:
    const NetClientReplication* replication_;
    NetClientReferences* fields_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* directory_;
    Array<NetPlacedName>* placed_ = nullptr;
    uint32 maxObjects_;
    bool unresolved_ = false;
};

} // namespace rocks::net
