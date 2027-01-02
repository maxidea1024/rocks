#include "NetSchemaDigest.h"

#include "NetGameLog.h"
#include "NetReplicatedTypes.h"

#include <Base/Compiler.h>
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Algorithms.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetTypeNames.h>
#include <NetReplication/NetTypeSchema.h>
#include <NetReplication/NetValueHash.h>
#include <Object/ClassDefaultInstance.h>
#include <Object/ObjectRegistry.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>

namespace rocks::net {

namespace {

// 넣는 것이나 차례를 바꾸면 올린다.
constexpr uint32 SchemaDigestVersion = 2;

static_assert(NetSessionHashBytes == ContentHash::Bytes);

// 없는 것도 까닭으로 가린다. 한쪽에만 있으면 해시가 달라야 한다.
enum class DefaultsMark : uint8 {
    Present = 1,
    Missing = 2
};

void AddInteger(Blake3Hasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(value)];
    for (uint8& byte : bytes) {
        byte = static_cast<uint8>(value);
        value >>= 8;
    }

    hasher.Update(Span<const uint8>(bytes));
}

void AddId(Blake3Hasher& hasher, const Guid& id) noexcept {
    AddInteger(hasher, id.high);
    AddInteger(hasher, id.low);
}

void AddPresent(Blake3Hasher& hasher, const ContentHash& hash) noexcept {
    AddInteger(hasher, static_cast<uint64>(DefaultsMark::Present));
    hasher.Update(Span<const uint8>(hash.bytes));
}

void AddMissing(Blake3Hasher& hasher, ClassDefaultsReason reason,
                ErrorCode error = ErrorCode::None) noexcept {
    AddInteger(hasher, static_cast<uint64>(DefaultsMark::Missing));
    AddInteger(hasher, static_cast<uint64>(reason));
    AddInteger(hasher, static_cast<uint64>(error));
}

Result<void> FailDefaults(const TypeLease& type, StringView why, ErrorCode error) noexcept {
    if (error != ErrorCode::OutOfMemory) {
        Log::Error(LogNetGame,
                   "The default values of {Type} cannot be compared with the server or the "
                   "clients: {Reason} ({Error})",
                   NetTypeName(type), why, ErrorCodeName(error));
    }

    return Result<void>::Failure(error);
}

// 언제나 같은 까닭으로 레코드를 만들지 못하는 클래스는 저장도 같은 오류로 실패한다. 그래서 갈릴
// 객체가 없고 까닭만 더한다. 만들 때마다 값이 다른 것은 두 쪽의 값을 견줄 수 없다.
Result<void> AddFailed(Blake3Hasher& hasher, const TypeLease& type,
                       const ClassDefaultsDiagnostic& why) noexcept {
    if (why.reason == ClassDefaultsReason::NonDeterministic) {
        return FailDefaults(type, "they are different every time", why.error);
    }

    AddMissing(hasher, why.reason, why.error);
    return Result<void>::Success();
}

// 레벨과 prefab이 값을 뺄 때의 기준이다. 저장하는 모든 필드가 들고 Transient는 없다.
Result<void> AddSavedDefaults(Blake3Hasher& hasher, const TypeLease& type) noexcept {
    auto status = ClassifyClassDefaults(type, NetAllocator());
    if (!status) {
        return FailDefaults(type, "they could not be read", status.Error());
    }

    const ClassDefaultsStatus& known = status.Value();
    switch (known.availability) {
    case ClassDefaultsAvailability::Present:
        // 에디터 빌드와 배포 빌드가 같은 값을 갖는 쪽이다.
        AddPresent(hasher, known.defaults->Fingerprint(ClassDefaultsConfiguration::Cooked));
        break;
    case ClassDefaultsAvailability::WithoutRecord:
        // 저장이 모든 값을 쓰므로 콘텐츠 해시가 덮는다.
        AddMissing(hasher, known.diagnostic.reason);
        break;
    case ClassDefaultsAvailability::Failed:
        return AddFailed(hasher, type, known.diagnostic);
    }

    return Result<void>::Success();
}

// 클래스가 선언한 subobject마다의 저장 기준이다. 소유 클래스가 InitSubobjectDefaults에서 바꾼 값은
// 여기에만 나타난다. 복제하지 않는 component의 자리도 든다.
Result<void> AddSavedSubobjectDefaults(Blake3Hasher& hasher, const TypeLease& type) noexcept {
    const Span<const SubobjectSchema> declared = type.Schema().subobjects;
    AddInteger(hasher, declared.Size());
    if (declared.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const SubobjectSchema& part : declared) {
        AddId(hasher, part.id);
        AddId(hasher, part.type);
        AddInteger(hasher, static_cast<uint64>(static_cast<int64>(part.attachParent)));
        AddInteger(hasher, part.flags);
    }

    ClassDefaultsDiagnostic why;
    auto defaults = AcquireSubobjectDefaults(type, NetAllocator(), &why);
    if (defaults) {
        for (const ClassDefaults& part : defaults.Value()) {
            AddPresent(hasher, part.Fingerprint(ClassDefaultsConfiguration::Cooked));
        }

        return Result<void>::Success();
    }

    return IsRememberedClassDefaultsFailure(why)
               ? AddFailed(hasher, type, why)
               : FailDefaults(type, ClassDefaultsReasonName(why.reason), defaults.Error());
}

// 클래스의 객체 하나와 선언 subobject를 World 없이 만든 한 벌이다.
class DefaultObjects {
public:
    // parts는 type의 표 순서다. 이것보다 오래 산다. partsError_는 기록 모드의 hook이 거절한
    // 까닭이다. 그때도 앞의 hook(가까운 base)이 준 값은 남는다.
    Result<void> TryCreate(TypeRegistry& types, const TypeLease& type,
                           Span<const TypeLease> parts) noexcept {
        if (auto made = owner_.Create(NetAllocator(), type); !made) {
            return made;
        }

        for (usize index = 0; index < parts.Size(); ++index) {
            auto made = parts_[index].Create(NetAllocator(), parts[index]);
            if (!made && made.Error() == ErrorCode::OutOfMemory) {
                return made;
            }

            if (!made) {
                partsError_ = made.Error();
                return Result<void>::Success();
            }

            objects_[index] = &parts_[index].GetMutable();
        }

        hasParts_ = true;
        auto applied = ApplySubobjectDefaults(types, type, owner_.GetMutable(),
                                              Span<Object* const>(objects_, parts.Size()), nullptr,
                                              Span<const ObjectHandle>(), parts);
        if (!applied && applied.Error() == ErrorCode::OutOfMemory) {
            return applied;
        }

        partsError_ = applied ? ErrorCode::None : applied.Error();
        return Result<void>::Success();
    }

    // 복제 필드의 값이다. table에 없는 부분은 자기 복제 필드가 없으므로 저장 기준이 덮는다.
    Result<ContentHash> Hash(const NetSchemaTable& table, const NetTypeSchema& type,
                             Span<const TypeLease> parts, NamePool* names) const noexcept {
        Blake3Hasher hasher;
        auto own = HashNetValues(type, owner_.Get(), names);
        if (!own) {
            return own;
        }

        hasher.Update(Span<const uint8>(own.Value().bytes));
        if (partsError_ != ErrorCode::None) {
            AddMissing(hasher, ClassDefaultsReason::EncodeFailed, partsError_);
        }

        if (!hasParts_) {
            return Result<ContentHash>::Success(hasher.Finish());
        }

        for (usize index = 0; index < parts.Size(); ++index) {
            const uint32 number = table.Find(parts[index].Id());
            if (number == NetSchemaTable::NotFound) {
                continue;
            }

            auto part = HashNetValues(*table.At(number), *objects_[index], names);
            if (!part) {
                return part;
            }

            AddPresent(hasher, part.Value());
        }

        return Result<ContentHash>::Success(hasher.Finish());
    }

private:
    ClassDefaultInstance owner_;
    ClassDefaultInstance parts_[MaxClassSubobjects];
    Object* objects_[MaxClassSubobjects]{};
    ErrorCode partsError_ = ErrorCode::None;
    bool hasParts_ = false;
};

// 복제 필드의 처음 값이다. 저장 기준에 없는 Transient 필드가 든다. 레벨에 놓이고 손대지 않은 객체의
// 것은 보내지 않으므로, 다르면 아무도 모르게 갈린다.
Result<void> AddReplicatedDefaults(Blake3Hasher& hasher, ObjectRegistry& objects,
                                   const NetSchemaTable& table,
                                   const NetTypeSchema& type) noexcept {
    const TypeLease& lease = type.Type();
    if (lease.Ops().construct == nullptr) {
        AddMissing(hasher, ClassDefaultsReason::Abstract);
        return Result<void>::Success();
    }

    const Span<const SubobjectSchema> declared = lease.Schema().subobjects;
    TypeLease leases[MaxClassSubobjects];
    for (usize index = 0; index < declared.Size(); ++index) {
        auto part = objects.Types().Acquire(declared[index].type);
        if (!part) {
            return FailDefaults(lease, "the type of a subobject is not registered", part.Error());
        }

        leases[index] = Move(part.Value());
    }

    // 두 벌이 함께 살아 있어야 주소에 기대는 값도 드러난다.
    const Span<const TypeLease> parts(leases, declared.Size());
    auto first = UniquePtr<DefaultObjects>::TryMake(NetAllocator());
    auto second = UniquePtr<DefaultObjects>::TryMake(NetAllocator());
    if (!first || !second) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = first.Value()->TryCreate(objects.Types(), lease, parts);
    if (made) {
        made = second.Value()->TryCreate(objects.Types(), lease, parts);
    }

    if (!made) {
        return FailDefaults(lease, "they could not be created", made.Error());
    }

    auto hash = first.Value()->Hash(table, type, parts, objects.Names());
    auto again = hash ? second.Value()->Hash(table, type, parts, objects.Names())
                      : Result<ContentHash>::Failure(hash.Error());
    if (!again) {
        return Result<void>::Failure(again.Error());
    }

    if (!(hash.Value() == again.Value())) {
        return FailDefaults(lease,
                            "its constructor or InitSubobjectDefaults gives a replicated field "
                            "another value every time",
                            ErrorCode::InvalidArgument);
    }

    AddPresent(hasher, hash.Value());
    return Result<void>::Success();
}

Result<ContentHash> HashType(ObjectRegistry& objects, const NetSchemaTable& table,
                             const NetTypeSchema& type) noexcept {
    Blake3Hasher hasher;
    AddId(hasher, type.Type().Id());
    hasher.Update(Span<const uint8>(type.Hash().bytes));
    auto added = AddSavedDefaults(hasher, type.Type());
    if (added) {
        added = AddSavedSubobjectDefaults(hasher, type.Type());
    }

    if (added) {
        added = AddReplicatedDefaults(hasher, objects, table, type);
    }

    return added ? Result<ContentHash>::Success(hasher.Finish())
                 : Result<ContentHash>::Failure(added.Error());
}

} // namespace

Result<void> NetSchemaDigest::TryBuild(ObjectRegistry& objects) noexcept {
    types_.Clear();
    hash_ = {};
    NetReplicatedTypes replicated;
    auto built = replicated.TryBuild(objects.Types());
    return built ? TryBuild(objects, replicated.Table()) : Move(built);
}

Result<void> NetSchemaDigest::TryBuild(ObjectRegistry& objects,
                                       const NetSchemaTable& table) noexcept {
    types_.Clear();
    hash_ = {};
    Blake3Hasher bundle;
    AddInteger(bundle, SchemaDigestVersion);
    AddInteger(bundle, table.Count());
    // 표의 차례가 곧 schema 번호이므로 번호까지 같다는 뜻이 된다.
    for (uint32 number = 0; number < table.Count(); ++number) {
        const NetTypeSchema& type = *table.At(number);
        auto hash = HashType(objects, table, type);
        auto added = hash ? types_.TryPushBack(NetTypeHash{type.Type().Id(), hash.Value()})
                          : Result<void>::Failure(hash.Error());
        if (!added) {
            types_.Clear();
            return added;
        }

        bundle.Update(Span<const uint8>(hash.Value().bytes));
    }

    // 입력은 기본값까지 제 해시에 들어 있다.
    AddInteger(bundle, static_cast<uint32>(table.Inputs().Size()));
    for (const SharedPtr<const NetInputSchema>& input : table.Inputs()) {
        bundle.Update(Span<const uint8>(input->Hash().bytes));
        if (auto added = types_.TryPushBack(NetTypeHash{input->Type().Id(), input->Hash()});
            !added) {
            types_.Clear();
            return added;
        }
    }

    algo::Sort(types_.View(), [](const NetTypeHash& left, const NetTypeHash& right) noexcept {
        return GuidLess(left.type, right.type);
    });
    for (usize index = 1; ROCKS_BUILD_RELEASE == 0 && index < types_.Size(); ++index) {
        if (types_[index - 1].type.high == types_[index].type.high) {
            const auto first = AcquireNetType(objects.Types(), types_[index - 1].type);
            const auto second = AcquireNetType(objects.Types(), types_[index].type);
            Log::Warning(LogNetGame,
                         "{First} and {Second} have stable IDs that start with the same 8 bytes. A "
                         "refused client may be told the wrong one of them",
                         first ? NetTypeName(first.Value()) : StringView("?"),
                         second ? NetTypeName(second.Value()) : StringView("?"));
        }
    }

    const ContentHash whole = bundle.Finish();
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        hash_.bytes[index] = whole.bytes[index];
    }

    return Result<void>::Success();
}

Result<void> NetSchemaDigest::DescribeChanges(const NetSchemaDigest& now, TypeRegistry& names,
                                              StringBuilderBase& out) const noexcept {
    constexpr uint32 MostNames = 8;
    uint32 count = 0;
    const auto note = [&](StringView change, TypeId type) noexcept {
        if (++count > MostNames) {
            return;
        }

        out.Append(count == 1 ? StringView() : StringView(", ")).Append(change);
        if (auto known = AcquireNetType(names, type); known) {
            out.Append(NetTypeName(known.Value()));
        } else {
            out.AppendFormat("{}", type);
        }
    };
    usize left = 0;
    usize right = 0;
    while (left < types_.Size() || right < now.types_.Size()) {
        if (right == now.types_.Size() ||
            (left < types_.Size() && GuidLess(types_[left].type, now.types_[right].type))) {
            note("removed ", types_[left].type);
            ++left;
        } else if (left == types_.Size() || GuidLess(now.types_[right].type, types_[left].type)) {
            note("added ", now.types_[right].type);
            ++right;
        } else {
            if (!(types_[left].hash == now.types_[right].hash)) {
                note("changed ", types_[left].type);
            }

            ++left;
            ++right;
        }
    }

    if (count > MostNames) {
        out.AppendFormat(" and {} more", count - MostNames);
    }

    return out.Status();
}

} // namespace rocks::net
