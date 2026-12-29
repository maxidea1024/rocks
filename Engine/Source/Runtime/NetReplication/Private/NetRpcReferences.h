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
class NetRpcOutboxHost;
class NetServerReplication;

// 호출 하나의 인자가 번호로 가리키지 못하는 것이다. 상태의 NetObjectReference::part가 여기의 자리를
// 적으므로 상태와 함께 둔다.
struct NetRpcLiterals {
    NetRpcLiterals() noexcept;

    Array<NetPlacedName> placed;
    // 서버만 쓴다. 곧 등록될 객체다.
    Array<ObjectHandle> unregistered;
};

// 번호 없이 내용을 싣는 참조 변환이다(Docs/Design/GameNetworking 8.15·8.16절). 이름은 글자,
// 에셋과 클래스는 ID다. 객체는 복제가 매긴 번호로, 번호가 없으면 레벨에 저장된 이름으로 가리킨다.
//
// 사용 예:
//   references.Begin(&stats, literals);
//   arguments.TryCapture(rpc, values, {.references = &references}, failed);
//   arguments.Write(writer, {.references = &references});
class NetRpcLiteralReferences : public NetPartialReferences {
public:
    // 호출 하나를 담거나 쓰기 앞에 부른다. literals는 이 호출의 상태와 함께 두는 것이고, 담을 때는
    // 비어 있다.
    void Begin(NetStatBlock* stats, NetRpcLiterals& literals) noexcept {
        literals_ = &literals;
        stats_ = stats;
    }

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override;
    NetObjectReference CurrentOf(const NetObjectReference& reference) noexcept override;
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

    // 번호가 없지만 곧 생길 객체인지다.
    virtual bool WillHaveNumber(ObjectHandle) const noexcept {
        return false;
    }

    // 번호로 쓴 객체다.
    virtual void OnNumbered(const NetObjectReference&) noexcept {
    }

    // 상대에 없는 객체다. 센다. 타입마다 한 번 알린다.
    void NoteMissing(ObjectHandle object) noexcept;

    // 담을 때 등록되지 않았던 객체를 가리키는지다.
    static bool IsUnregistered(const NetObjectReference& reference) noexcept {
        return reference.IsPlaced() && (reference.part & UnregisteredPart) != 0;
    }

private:
    ObjectHandle UnregisteredOf(const NetObjectReference& reference) const noexcept {
        return literals_->unregistered[reference.part & ~UnregisteredPart];
    }

    // part에서 이 bit가 서면 NetRpcLiterals::unregistered의 자리다.
    static constexpr uint32 UnregisteredPart = 0x8000'0000;

    static void WriteId(NetBitWriter& writer, const NetToken& token) noexcept;
    void WriteNumber(NetBitWriter& writer, const NetObjectReference& reference) noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* directory_;
    StringView receivers_;
    NetStatBlock* stats_ = nullptr;
    NetRpcLiterals* literals_ = nullptr;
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

    // 번호가 없는 객체를 만나면 묻는다. null이면 모두 없는 객체다.
    void SetHost(NetRpcOutboxHost* host) noexcept {
        host_ = host;
    }

    // 담을 때 등록되지 않았던 것 가운데 아직도 기다릴 것이 있는지다.
    bool MustWait(const NetRpcLiterals& literals) const noexcept;
    // 끝내 번호를 얻지 못해 null로 가는 것을 세고 알린다. 쓰기 앞에 한 번 부른다.
    void NoteUnregistered(const NetRpcLiterals& literals) noexcept;

    // 뒤에 쓰는 객체의 번호를 겹치지 않게 targets에 더한다. null이면 그만둔다.
    void CollectTargets(Array<NetObjectReference>* targets) noexcept {
        targets_ = targets;
        lostTarget_ = false;
    }

    // 메모리가 없어 적지 못한 번호가 있다.
    bool HasLostTarget() const noexcept {
        return lostTarget_;
    }

    // 켠 동안 아직 등록되지 않은 객체를 가장 긴 번호의 폭으로 쓴다. 크기를 잴 때만 쓴다.
    void SetMeasuring(bool on) noexcept {
        measuring_ = on;
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;

private:
    NetObjectReference NumberOf(ObjectHandle object) const noexcept override;
    uint32 IndexBits() const noexcept override;
    bool WillHaveNumber(ObjectHandle object) const noexcept override;
    void OnNumbered(const NetObjectReference& reference) noexcept override;

    const NetServerReplication* replication_;
    NetRpcOutboxHost* host_ = nullptr;
    Array<NetObjectReference>* targets_ = nullptr;
    bool lostTarget_ = false;
    bool measuring_ = false;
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

// 번호로 찾을 수 없지만 이쪽에 있는 객체의 부분 하나다. number는 NetObjectReference::part다.
struct NetRpcOwnPart {
    uint32 number = 0;
    ObjectHandle object{};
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
        own_ = NetObjectId{};
        ownParts_ = {};
        unresolved_ = false;
    }

    // Begin 뒤에 부른다. object의 번호는 복제에 묻지 않고 parts에서 찾는다.
    void SetOwn(NetObjectId object, Span<const NetRpcOwnPart> parts) noexcept {
        own_ = object;
        ownParts_ = parts;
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
    ObjectHandle FindNumbered(const NetObjectReference& reference) const noexcept;

    Array<NetPlacedName>* placed_ = nullptr;
    NetObjectId own_{};
    Span<const NetRpcOwnPart> ownParts_{};
    uint32 maxObjects_;
    bool unresolved_ = false;
};

} // namespace rocks::net
