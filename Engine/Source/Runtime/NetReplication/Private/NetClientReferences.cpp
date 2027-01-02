#include "NetClientReferences.h"

#include "NetOriginWire.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Core/Text/NamePool.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetTypeNames.h>

namespace rocks::net {

namespace {

constexpr uint32 MaxReported = 64;

} // namespace

NetClientReferences::NetClientReferences(const NetClientReplication& replication,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         NetPlacedDirectory* directory, uint32 maxObjects,
                                         uint32 maxNewNames) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), tokens_(maxNewNames), directory_(directory), maxObjects_(maxObjects) {
}

Result<NetObjectReference> NetClientReferences::FindObject(ObjectHandle object,
                                                           bool allowPlaced) noexcept {
    using Found = Result<NetObjectReference>;
    const NetObjectReference live = replication_->FindLive(object);
    if (!live.IsNull() || object.IsNull() || !allowPlaced || directory_ == nullptr) {
        return Found::Success(live);
    }

    const auto name = directory_->Describe(object);
    if (!name || name.Value().IsNull()) {
        return name ? Found::Success(live) : Found::Failure(name.Error());
    }

    // 이 표의 번호는 이쪽이 매긴다. 받은 적이 없는 이름이어도 넣어야 null과 구별된다.
    const auto number = placed_.FindOrAdd(name.Value());
    return number ? Found::Success(NetObjectReference{.part = number.Value()})
                  : Found::Failure(number.Error());
}

Result<void> NetClientReferences::CheckName(Name name) noexcept {
    const auto text = names_->Acquire(name);
    return text ? Result<void>::Success() : Result<void>::Failure(text.Error());
}

Result<ObjectHandle> NetClientReferences::ObjectOf(const NetObjectReference& reference,
                                                   TypeId expected) noexcept {
    const auto found = reference.IsPlaced()
                           ? FindPlaced(reference.part)
                           : Result<ObjectHandle>::Success(replication_->Find(reference));
    if (!found) {
        return Result<ObjectHandle>::Failure(found.Error());
    }

    const ObjectHandle object = found.Value();
    const auto type = object.IsNull() ? Result<TypeLease>::Failure(ErrorCode::NotFound)
                                      : registry_->AcquireType(access_, object);
    if (!type) {
        return IsTransient(type.Error()) ? Result<ObjectHandle>::Failure(type.Error())
                                         : Result<ObjectHandle>::Success(ObjectHandle{});
    }

    const auto fits = CheckObjectTarget(*registry_, access_, type.Value(), expected);
    if (fits) {
        return Result<ObjectHandle>::Success(object);
    }

    if (IsTransient(fits.Error())) {
        return Result<ObjectHandle>::Failure(fits.Error());
    }

    if (reference.IsPlaced()) {
        const NetPlacedName& name = placed_.At(reference.part).name;
        if (ShouldReport(NetApplyRejection::Reference)) {
            Log::Error(LogNetRepl,
                       "A replicated reference cannot hold level object {Entity}:{Index}, which "
                       "is a {Type}. It stays null",
                       name.entity, name.index, NetTypeName(type.Value()));
        }
    } else if (ShouldReport(NetApplyRejection::Reference)) {
        Log::Error(
            LogNetRepl,
            "A replicated reference cannot hold object {Index}, which is a {Type}. It stays null",
            reference.object.Index(), NetTypeName(type.Value()));
    }

    return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
}

Result<ObjectHandle> NetClientReferences::FindPlaced(uint32 number) noexcept {
    using Found = Result<ObjectHandle>;
    if (directory_ == nullptr) {
        return Found::Success(ObjectHandle{});
    }

    NetPlacedNames::Entry& entry = placed_.At(number);
    const auto found = directory_->Find(entry.name);
    if (!found) {
        return Found::Failure(ErrorCode::OutOfMemory);
    }

    // 앞에 본 것과 다르면 다른 필드도 다시 써야 한다. 다음 적용 단계에 한다.
    if (auto seen = placed_.See(number, found.Value().object, found.Value().layoutDiffers); !seen) {
        return Found::Failure(seen.Error());
    }

    if (!found.Value().layoutDiffers) {
        return Found::Success(found.Value().object);
    }

    if (!entry.toldLayout) {
        entry.toldLayout = true;
        Log::Error(LogNetRepl,
                   "Level object {Entity}:{Index} is not the same here as on the server: the saved "
                   "components before it differ. Fields that refer to it stay null",
                   entry.name.entity, entry.name.index);
    }

    return Found::Failure(ErrorCode::TypeMismatch);
}

uint32 NetClientReferences::LookAgain(bool verify) noexcept {
    if (directory_ == nullptr) {
        return 0;
    }

    const uint64 revision = directory_->Revision();
    const bool told = revision != placedRevision_;
    if (!told && !verify) {
        return 0;
    }

    bool all = true;
    uint32 missed = 0;
    for (uint32 number = 1; number <= placed_.Count(); ++number) {
        NetPlacedNames::Entry& entry = placed_.At(number);
        if (!entry.seen) {
            continue; // 아직 쓴 필드가 없다
        }

        const ObjectHandle before = entry.object;
        const bool differed = entry.layoutDiffers;
        const auto found = directory_->Find(entry.name);
        if (!found || !placed_.See(number, found.Value().object, found.Value().layoutDiffers)) {
            all = false;
            continue;
        }

        if (told || (entry.object == before && entry.layoutDiffers == differed)) {
            continue;
        }

        ++missed;
        if (!entry.toldSilent) {
            entry.toldSilent = true;
            Log::Error(LogNetRepl,
                       "Level object {Entity}:{Index} appeared or ended, but the world did not say "
                       "that its placed objects changed",
                       entry.name.entity, entry.name.index);
        }
    }

    if (all) {
        placedRevision_ = revision;
    }

    return missed;
}

Result<void> NetClientReferences::CheckClass(TypeId type, TypeId base) noexcept {
    // 폐기된 클래스도 받는다. 서버의 저장된 값에 남아 있을 수 있고, 거절하면 이쪽만 null이 된다.
    const auto checked = CheckClassTarget(*registry_, access_, type, base);
    if (checked) {
        return Result<void>::Success();
    }

    if (IsTransient(checked.Error())) {
        return Result<void>::Failure(checked.Error());
    }

    if (ShouldReport(NetApplyRejection::Class)) {
        Log::Error(LogNetRepl,
                   "A replicated field cannot hold class {Class}: {Error}. It stays null, or "
                   "its entry is left out when it is a key",
                   type, ErrorCodeName(checked.Error()));
    }

    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

bool NetClientReferences::ShouldReport(NetApplyRejection rejection) noexcept {
    uint32& reported = reported_[static_cast<usize>(rejection)];
    if (reported > MaxReported) {
        return false;
    }

    if (++reported > MaxReported) {
        constexpr StringView Names[] = {"classes", "references", "field values"};
        Log::Error(LogNetRepl,
                   "More received {Rejection} cannot be held. They are only counted in "
                   "net.repl.apply_rejected",
                   Names[static_cast<usize>(rejection)]);
        return false;
    }

    return true;
}

Result<NetObjectReference> NetClientReferences::ReadObject(NetBitReader& reader) noexcept {
    using Read = Result<NetObjectReference>;
    bool placed = false;
    const NetObjectReference numbered =
        ReadObjectReference(reader, indexBits_, maxObjects_, &placed);
    if (!placed) {
        return Read::Success(numbered);
    }

    const auto token = ReadToken(reader, NetTokenKind::Placed, names_, tokens_);
    if (!token) {
        return Read::Failure(token.Error());
    }

    if (reader.HasFailed() || token.Value().kind == NetTokenKind::None) {
        reader.MarkFailed(); // null은 앞의 bit로 온다
        return Read::Success(NetObjectReference{});
    }

    const auto number = placed_.FindOrAdd(token.Value().Placed());
    if (!number) {
        return Read::Failure(number.Error());
    }

    if (number.Value() == 0) {
        reader.MarkFailed(); // 보내는 쪽의 상한이 같다. 규칙을 어겼다
    }

    return Read::Success(NetObjectReference{.part = number.Value()});
}

Result<Name> NetClientReferences::ReadName(NetBitReader& reader) noexcept {
    auto token = ReadToken(reader, NetTokenKind::Name, names_, tokens_);
    if (!token && token.Error() == ErrorCode::CapacityExceeded) {
        Log::Error(LogNetRepl, "The server sent more new names than this process can take");
    }

    return token ? Result<Name>::Success(token.Value().name) : Result<Name>::Failure(token.Error());
}

Result<Guid> NetClientReferences::ReadId(NetBitReader& reader, NetTokenKind kind) noexcept {
    auto token = ReadToken(reader, kind, names_, tokens_);
    return token ? Result<Guid>::Success(token.Value().id) : Result<Guid>::Failure(token.Error());
}

Result<AssetId> NetClientReferences::ReadAsset(NetBitReader& reader) noexcept {
    auto id = ReadId(reader, NetTokenKind::Asset);
    return id ? Result<AssetId>::Success(AssetId{id.Value()})
              : Result<AssetId>::Failure(id.Error());
}

Result<TypeId> NetClientReferences::ReadClass(NetBitReader& reader) noexcept {
    return ReadId(reader, NetTokenKind::Class);
}

Result<UniquePtr<NetKeptOrigin>> NetClientReferences::ReadOrigin(NetBitReader& reader) noexcept {
    const auto token = ReadToken(reader, NetTokenKind::Prefab, names_, tokens_);
    return token ? ReadOriginPlace(reader, token.Value())
                 : Result<UniquePtr<NetKeptOrigin>>::Failure(token.Error());
}

} // namespace rocks::net
