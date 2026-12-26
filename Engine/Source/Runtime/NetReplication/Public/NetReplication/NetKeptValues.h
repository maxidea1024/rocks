#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NetReplication/NetComparedValue.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
struct ObjectAccessContext;
} // namespace rocks

namespace rocks::net {

class NetSchemaCache;
class NetServerReplication;
class NetTypeSchema;

// 객체 하나의 복제 필드를 어느 때의 값으로 담아 두고 나중에 그대로인지 묻는다(Docs/Design/
// GameNetworking 6.55절). 보내는 값으로 양자화해 견주므로, 보내면 같아질 차이는 없는 것이다. 참조는
// 번호가 아니라 handle로 견준다. Registry의 소유 스레드에서만 쓴다.
//
// 사용 예:
//   NetKeptValues kept;
//   if (auto done = kept.TryKeep(registry, access, schemas, object); !done) { return done; }
//   ... // 게임 코드가 돈다
//   const NetKeptValues::Change change = kept.FindChange(registry, access, schemas, &server);
//   if (!change.found) { /* 그대로다 */ }
class NetKeptValues {
public:
    struct Change {
        bool found = false;
        // 견줄 메모리가 없어 바뀐 것으로 쳤다.
        bool outOfMemory = false;
        // 처음으로 다른 필드의 schema 번호다. 필드를 견주지 못했으면 AnyField다.
        uint32 field = AnyField;
    };

    static constexpr uint32 AnyField = NumericLimits<uint32>::Max();

    ROCKS_NETREPLICATION_API NetKeptValues() noexcept;
    ROCKS_NETREPLICATION_API ~NetKeptValues();
    ROCKS_NETREPLICATION_API NetKeptValues(NetKeptValues&& other) noexcept;
    ROCKS_NETREPLICATION_API NetKeptValues& operator=(NetKeptValues&& other) noexcept;
    NetKeptValues(const NetKeptValues&) = delete;
    NetKeptValues& operator=(const NetKeptValues&) = delete;

    // object의 지금 값을 담는다. 앞에 담은 것은 버린다. 양자화할 수 없는 값은 바뀐 것으로 남는다.
    // 실패하면 비어 있다. 오류: 객체를 얻지 못한 오류, NetSchemaCache::Find의 오류, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryKeep(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  NetSchemaCache& schemas,
                                                  ObjectHandle object) noexcept;

    // 담은 객체의 지금 값이 담은 값과 다른지다. 비었거나, 객체가 없어졌거나, 타입을 다시
    // 등록했으면 다르다.
    //
    // sender를 주면, 그 서버가 번호로 가리키지 못하는 객체를 가리키는 필드도 다른 것으로 친다.
    // 복제하지 않는 객체와 null은 보내는 상태가 같다. 그대로라고 하면 나중에 게임이 그 참조를
    // 지워도 바뀐 것이 없어 가지 않고, 받는 쪽은 저장된 객체를 계속 가리킨다. 없어진 객체의
    // handle이 남은 약한 참조도 같다.
    //
    // 번호가 first보다 작은 필드는 보지 않는다. 다른 필드를 모두 볼 때는 앞의 답 다음 번호부터 다시
    // 묻는다.
    ROCKS_NETREPLICATION_API Change FindChange(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               NetSchemaCache& schemas,
                                               const NetServerReplication* sender = nullptr,
                                               uint32 first = 0) const noexcept;

    // schema 번호가 field인 필드의 이름이다. 담은 것이 있는 동안 유효하다. AnyField면 비어 있다.
    ROCKS_NETREPLICATION_API StringView FieldName(uint32 field) const noexcept;

    // schema 번호가 field인 필드가 든 원본 필드의 ID(FieldSchema::id)다. 담은 것이 없거나 지금 그
    // 타입이 없거나 AnyField면 빈 값이다.
    ROCKS_NETREPLICATION_API Guid SourceField(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              uint32 field) const noexcept;

    ObjectHandle Object() const noexcept {
        return object_;
    }

private:
    ObjectHandle object_{};
    // 값보다 오래 산다.
    SharedPtr<const NetTypeSchema> type_;
    // schema 번호 순이다. 빈 것은 양자화하지 못한 값이다.
    Array<NetComparedValue> values_;
};

} // namespace rocks::net
