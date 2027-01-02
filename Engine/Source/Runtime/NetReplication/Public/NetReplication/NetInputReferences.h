#pragma once

#include <NetReplication/NetPartialReferences.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

class NetClientReplication;
class NetServerReplication;

// 입력에 든 객체 참조의 변환이다(Docs/Design/GameNetworking 9.19절). 번호로만 싣는다. 번호가 없는
// 객체와, 찾지 못하거나 타입이 맞지 않는 객체는 null이다. 그것은 위반이 아니다.
//
// 사용 예:
//   NetInputServerReferences references(replication, connection, world.Objects(), world.Access());
//   ticks.ReadInput(reader, arrivalNs, {.references = &references});
class ROCKS_NETREPLICATION_API NetInputReferences : public NetPartialReferences {
public:
    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override;
    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override;

protected:
    NetInputReferences(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : NetPartialReferences(nullptr), registry_(&registry), access_(access) {
    }

private:
    virtual NetObjectReference NumberOf(ObjectHandle object) const noexcept = 0;
    // 없으면 null이다.
    virtual ObjectHandle Find(const NetObjectReference& reference) const noexcept = 0;
    // 상대가 가리킬 수 있는 것인지다.
    virtual bool Knows(const NetObjectReference& reference) const noexcept = 0;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
};

// 입력을 만들어 보내는 쪽의 것이다.
class ROCKS_NETREPLICATION_API NetInputClientReferences final : public NetInputReferences {
public:
    NetInputClientReferences(const NetClientReplication& replication, ObjectRegistry& registry,
                             const ObjectAccessContext& access) noexcept
        : NetInputReferences(registry, access), replication_(&replication) {
    }

private:
    NetObjectReference NumberOf(ObjectHandle object) const noexcept override;
    ObjectHandle Find(const NetObjectReference& reference) const noexcept override;
    bool Knows(const NetObjectReference& reference) const noexcept override;

    const NetClientReplication* replication_;
};

// 연결 하나가 보낸 입력을 읽는 쪽의 것이다. 그 연결이 아는 객체만 푼다.
class ROCKS_NETREPLICATION_API NetInputServerReferences final : public NetInputReferences {
public:
    NetInputServerReferences(const NetServerReplication& replication, uint32 connection,
                             ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : NetInputReferences(registry, access), replication_(&replication),
          connection_(connection) {
    }

private:
    NetObjectReference NumberOf(ObjectHandle object) const noexcept override;
    ObjectHandle Find(const NetObjectReference& reference) const noexcept override;
    bool Knows(const NetObjectReference& reference) const noexcept override;

    const NetServerReplication* replication_;
    uint32 connection_;
};

} // namespace rocks::net
