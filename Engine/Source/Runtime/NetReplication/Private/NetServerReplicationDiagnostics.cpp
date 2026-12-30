#include "NetFieldReports.h"
#include "NetReplicationLog.h"
#include "NetServerReferences.h"

#include <Base/Compiler.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>

// 오래도록 null로만 가는 참조를 찾는다(Docs/Design/GameNetworking 6.47절).
namespace rocks::net {

void NetServerReplication::ReportMissingTargets(uint64 nowNs) noexcept {
    if (IsReleaseBuild || nowNs - targetsSeenNs_ < MissingTargetNs) {
        return;
    }

    targetsSeenNs_ = nowNs;
    capture_.VisitLastingMissing([this](NetStateRef user, uint32 field, uint64 target) noexcept {
        NoteMissingTarget(user, field, target);
    });
}

void NetServerReplication::NoteMissingTarget(NetStateRef user, uint32 field,
                                             uint64 target) noexcept {
    const NetSchema& schema = store_.Type(user)->Schema();
    const NetSchemaField& schemaField = schema.Fields()[field];
    for (const Guid& allowed : allowedMissing_) {
        if (allowed == schemaField.id) {
            return;
        }
    }

    // NetReferenceTarget::KeyOf와 짝이다. 어느 쪽이든 게임이 이미 없앴으면 null이 맞는 값이다.
    const ObjectHandle missing{registry_->HandleDomain(), static_cast<uint32>(target),
                               static_cast<uint32>(target >> 32)};
    const auto targetType = registry_->AcquireType(access_, missing);
    const auto userType = registry_->AcquireType(access_, store_.Object(user));
    // 표에 없는 타입은 처음 가리켰을 때 이미 알렸다(NetServerReferences). 이름표가 차서 못 가리키는
    // 것은 그때 알리지 않았다.
    const bool refused = references_->IsPlacedNameRefused(missing);
    if (!targetType || !userType ||
        (!refused && table_->Find(targetType.Value().Id()) == NetSchemaTable::NotFound) ||
        !missingTargets_->TakeFirst(userType.Value().Id(), schemaField.id)) {
        return;
    }

    const NetObjectId id = Find(store_.Object(user));
    if (refused) {
        Log::Warning(LogNetRepl,
                     "{Field} of a {Type} (#{Index}.{Generation}) refers to a {Target} in a level, "
                     "but too many level objects are referred to. Clients get null",
                     schemaField.name, NetTypeName(userType.Value()), id.Index(),
                     uint32{id.Generation()}, NetTypeName(targetType.Value()));
        return;
    }

    Log::Warning(LogNetRepl,
                 "{Field} of a {Type} (#{Index}.{Generation}) refers to a {Target} that is not "
                 "replicated, for more than {Seconds} seconds. Clients get null. The console "
                 "command 'net.object' tells why an actor is not replicated",
                 schemaField.name, NetTypeName(userType.Value()), id.Index(),
                 uint32{id.Generation()}, NetTypeName(targetType.Value()),
                 MissingTargetNs / 1'000'000'000);
}

} // namespace rocks::net
