#include "SmartObjectCollectionId.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectRegistry.h>
#include <World/EntityRef.h>

namespace rocks {

namespace {

// 형식을 바꾸면 새 판 이름을 쓴다.
constexpr StringView SmartObjectCollectionDomain = "Rocks.SmartObjects.CollectionObject.v1";

} // namespace

Guid SmartObjectCollectionId(const Guid& entity, StringView path) noexcept {
    const GuidByteArray entityBytes = GuidBytes(entity);
    const Span<const uint8> parts[] = {
        entityBytes.View(),
        Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount())};
    return DeriveGuid(SmartObjectCollectionDomain, Span<const Span<const uint8>>(parts));
}

Result<Guid> SmartObjectCollectionId(World& world, ObjectHandle component) noexcept {
    auto ref = world.MakeEntityRef(world.Objects().ObjectAllocator(), component);
    if (!ref) {
        return Result<Guid>::Failure(ref.Error());
    }

    return Result<Guid>::Success(
        SmartObjectCollectionId(ref.Value().entity, ref.Value().subPath.View()));
}

} // namespace rocks
