#include "NetClientWriteGuard.h"

#include "NetReplicationLog.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetObjectHost.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

NetClientWriteGuard::NetClientWriteGuard(const NetClientReplication& owner, NetObjectHost& host,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access) noexcept
    : owner_(owner), host_(host), registry_(registry), access_(access) {
}

NetClientWriteGuard::~NetClientWriteGuard() {
    // Registry가 먼저 없어졌거나 다른 것이 걸렸으면 이미 떨어져 있다.
    if (IsAttached()) {
        if (auto detached = registry_.SetNetDirtySink(access_, nullptr); !detached) {
            Log::Error(LogNetRepl, "Could not detach from the object registry: {Error}",
                       ErrorCodeName(detached.Error()));
        }
    }
}

bool NetClientWriteGuard::TryAttach() noexcept {
    if (registry_.HasNetDirtySink()) {
        Log::Warning(LogNetRepl,
                     "Writes to received fields are not reported (net.debug.warn_client_write), "
                     "because something else already watches the objects of this world");
        return false;
    }

    auto attached = registry_.SetNetDirtySink(access_, this);
    if (!attached) {
        Log::Warning(LogNetRepl,
                     "Writes to received fields are not reported (net.debug.warn_client_write): "
                     "{Error}",
                     ErrorCodeName(attached.Error()));
    }

    return static_cast<bool>(attached);
}

void NetClientWriteGuard::Watch(ObjectHandle object) noexcept {
    if (!IsAttached() || object.IsNull()) {
        return; // 감시하는 객체가 없는 사이 다른 것이 걸렸다
    }

    const auto watched = registry_.WatchNetDirty(access_, object);
    if (watched || watched.Error() == ErrorCode::Destroyed ||
        watched.Error() == ErrorCode::StaleHandle || watchFailed_) {
        return;
    }

    watchFailed_ = true;
    Log::Warning(LogNetRepl,
                 "Writes to some received objects are not reported (net.debug.warn_client_write): "
                 "{Error}",
                 ErrorCodeName(watched.Error()));
}

void NetClientWriteGuard::Unwatch(ObjectHandle object) noexcept {
    // 이미 회수된 객체는 꺼져 있다.
    if (IsAttached() && !object.IsNull()) {
        (void)registry_.UnwatchNetDirty(access_, object);
    }
}

void NetClientWriteGuard::OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept {
    // 쓰기의 한가운데다. 객체의 값은 읽지 않는다. 게임이 이미 없앤 객체면 타입을 얻지 못하고, 그
    // 값은 누구도 보지 않는다.
    const auto type = registry_.AcquireType(access_, object);
    if (!type) {
        return;
    }

    const FieldSchema& written = type.Value().Schema().fields[type.Value().NetFieldAt(field)];
    // 받은 값을 쓰는 중이어도 물어야 남지 않는다.
    if (host_.TakeSavedReference(object, written.id) || paused_ != 0) {
        return;
    }

    if (written.net != nullptr && written.net->predicted) {
        return; // 조종하는 쪽이 쓰는 필드다
    }

    ++count_;
    if (!reported_.TakeFirst(type.Value().Id(), written.id)) {
        return;
    }

    const NetObjectReference place = owner_.FindReference(object);
    Log::Warning(LogNetRepl,
                 "This client wrote {Field} of a {Type} (#{Index}.{Generation}), which the server "
                 "replicates. The value stays wrong until it changes on the server. Check "
                 "HasAuthority() before setting it",
                 NetFieldName(written), NetTypeName(type.Value()), place.object.Index(),
                 uint32{place.object.Generation()});
}

void NetClientWriteGuard::OnNetObjectReclaimed(ObjectHandle) noexcept {
    // 이미 꺼졌다. 적어 둔 것이 없다.
}

void NetClientWriteGuard::OnNetTypeReplaced(ObjectHandle) noexcept {
    // 필드는 쓸 때마다 지금 타입에서 찾는다.
}

} // namespace rocks::net
