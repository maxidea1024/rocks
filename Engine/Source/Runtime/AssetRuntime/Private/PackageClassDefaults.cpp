#include <AssetRuntime/PackageClassDefaults.h>
#include <Base/Endian.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Guid.h>

namespace rocks {

namespace {

// 합친 지문의 앞머리다. 넣는 값이나 순서를 바꾸면 번호를 올린다.
constexpr StringView SubobjectFingerprintDomain = "PackageClassDefaults.Subobjects.1";

void HashNumber(ContentHasher& hasher, uint32 value) noexcept {
    uint8 bytes[4];
    StoreLittleEndian<uint32>(bytes, value);
    hasher.Update(bytes);
}

void HashId(ContentHasher& hasher, const Guid& id) noexcept {
    uint8 bytes[16];
    StoreLittleEndian<uint64>(bytes, id.high);
    StoreLittleEndian<uint64>(bytes + 8, id.low);
    hasher.Update(bytes);
}

// 길이를 앞에 두어 이어진 값과 섞이지 않게 한다.
void HashText(ContentHasher& hasher, Span<const char> text) noexcept {
    HashNumber(hasher, static_cast<uint32>(text.Size()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.Size()));
}

void HashState(ContentHasher& hasher, ClassDefaultsAvailability availability,
               const ContentHash& fingerprint) noexcept {
    HashNumber(hasher, static_cast<uint32>(availability));
    if (availability == ClassDefaultsAvailability::Present) {
        hasher.Update(Span<const uint8>(fingerprint.bytes, ContentHash::Bytes));
    }
}

// lease 클래스 자기 레코드의 상태다(선언 subobject를 보지 않는다).
Result<PackageClassDefaultsState> OwnState(const TypeLease& lease,
                                           ClassDefaultsConfiguration configuration,
                                           Allocator& scratch) noexcept {
    auto status = ClassifyClassDefaults(lease, scratch);
    if (!status) {
        return Result<PackageClassDefaultsState>::Failure(status.Error());
    }

    PackageClassDefaultsState state;
    state.availability = status.Value().availability;
    state.diagnostic = status.Value().diagnostic;
    if (state.availability == ClassDefaultsAvailability::Present) {
        state.fingerprint = status.Value().defaults->Fingerprint(configuration);
    }

    return Result<PackageClassDefaultsState>::Success(state);
}

} // namespace

Result<PackageClassDefaultsState>
ResolvePackageClassDefaults(TypeRegistry& types, const TypeLease& lease,
                            ClassDefaultsConfiguration configuration, Allocator& scratch) noexcept {
    using Out = Result<PackageClassDefaultsState>;
    auto own = OwnState(lease, configuration, scratch);
    if (!own) {
        return own;
    }

    const TypeSchema& schema = lease.Schema();
    const Span<const SubobjectSchema> table = schema.subobjects;
    if (table.IsEmpty() || own.Value().availability == ClassDefaultsAvailability::Failed) {
        return own;
    }

    ClassDefaultsDiagnostic why;
    auto declared = AcquireSubobjectDefaults(lease, scratch, &why);
    if (!declared) {
        if (!IsRememberedClassDefaultsFailure(why)) {
            return Out::Failure(declared.Error());
        }

        if (!IsClassWithoutDefaults(why.reason)) {
            PackageClassDefaultsState failed;
            failed.diagnostic = why;
            return Out::Success(failed);
        }
    }

    // 표의 순서는 선언 순서라 필드를 옮기기만 해도 바뀐다. 값의 뜻은 그대로이므로 id 순으로 넣는다.
    uint16 order[MaxClassSubobjects];
    ROCKS_ASSERT(table.Size() <= MaxClassSubobjects);
    for (usize index = 0; index < table.Size(); ++index) {
        order[index] = static_cast<uint16>(index);
    }

    algo::Sort(Span<uint16>(order, table.Size()), [&](uint16 left, uint16 right) noexcept {
        return GuidLess(table[left].id, table[right].id);
    });

    ContentHasher hasher;
    HashText(hasher, Span<const char>(SubobjectFingerprintDomain.Data(),
                                      SubobjectFingerprintDomain.ByteCount()));
    HashState(hasher, own.Value().availability, own.Value().fingerprint);
    HashNumber(hasher, static_cast<uint32>(table.Size()));
    for (usize position = 0; position < table.Size(); ++position) {
        const usize index = order[position];
        const SubobjectSchema& entry = table[index];
        auto type = types.Acquire(entry.type);
        if (!type) {
            return Out::Failure(type.Error());
        }

        auto typeState = OwnState(type.Value(), configuration, scratch);
        if (!typeState) {
            return typeState;
        }

        HashId(hasher, entry.id);
        HashId(hasher, entry.type);
        HashText(hasher, SubobjectObjectName(schema, entry.id));
        HashState(hasher, typeState.Value().availability, typeState.Value().fingerprint);
        HashState(hasher,
                  declared ? ClassDefaultsAvailability::Present
                           : ClassDefaultsAvailability::WithoutRecord,
                  declared ? declared.Value()[index].Fingerprint(configuration) : ContentHash{});
    }

    PackageClassDefaultsState state;
    state.availability = ClassDefaultsAvailability::Present;
    state.fingerprint = hasher.Finish();
    return Out::Success(state);
}

} // namespace rocks
