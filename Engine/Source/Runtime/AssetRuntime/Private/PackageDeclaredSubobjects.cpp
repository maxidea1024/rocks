#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>

// 읽은 Exports의 선언 subobject를 지금 클래스와 견준다(Docs/Design/AssetSystem 5.8절 4).
namespace rocks {

namespace {

constexpr LogCategory LogPackageSubobjects{"PackageSubobjects"};

StringView SchemaText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

bool Declares(const TypeSchema& owner, const Guid& subobject) noexcept {
    for (const SubobjectSchema& entry : owner.subobjects) {
        if (entry.id == subobject) {
            return true;
        }
    }

    return false;
}

// owner가 선언한 subobject 가운데 지금 이름이 name과 같은(대소문자 무시 — Registry의 형제 규칙)
// 것의 이름이다. 없으면 빈 뷰다. 오류는 비교 키의 할당 실패다.
Result<StringView> FindSameName(Allocator& allocator, const TypeSchema& owner,
                                StringView name) noexcept {
    StringBuilder<128> key(allocator);
    if (auto made = TryMakeNameComponentKey(name, key); !made) {
        // 이름 형식의 손상은 그래프 1단계가 같은 규칙으로 거부한다.
        return made.Error() == ErrorCode::InvalidArgument
                   ? Result<StringView>::Success({})
                   : Result<StringView>::Failure(made.Error());
    }

    for (const SubobjectSchema& entry : owner.subobjects) {
        const StringView declared = SchemaText(SubobjectObjectName(owner, entry.id));
        StringBuilder<128> other(allocator);
        if (auto made = TryMakeNameComponentKey(declared, other); !made) {
            return Result<StringView>::Failure(made.Error());
        }

        if (other.View() == key.View()) {
            return Result<StringView>::Success(declared);
        }
    }

    return Result<StringView>::Success({});
}

} // namespace

Result<void> PackageLoadState::CheckDeclaredSubobjects(AssetDiagnostic* failure) noexcept {
    const AssetId asset = contents_.header.assetId;
    const bool cooked = contents_.header.kind == PackageKind::Cooked;
    const Array<PackageExportEntry>& exports = contents_.exports;
    // 깊이 우선 순서라 형제가 대개 이어진다. 소유 타입을 자식마다 다시 얻지 않는다.
    uint32 ownerIndex = 0;
    TypeLease owner;
    for (usize index = 0; index < exports.Size(); ++index) {
        const PackageExportEntry& entry = exports[index];
        const bool declared = entry.subobjectId != Guid{};
        // 쿠킹 패키지는 소유 타입의 지문이 이름까지 덮는다. 이름을 견줄 일이 남지 않는다.
        if (entry.outerIndex == 0 || (cooked && !declared)) {
            continue;
        }

        if (ownerIndex != entry.outerIndex) {
            auto acquired = types_.Acquire(exports[entry.outerIndex - 1].type);
            if (!acquired) {
                return FailAsset<void>(failure, AssetDiagnosticCode::None, acquired.Error(), asset,
                                       static_cast<uint32>(PackageSectionKind::Exports),
                                       entry.outerIndex);
            }

            owner = Move(acquired.Value());
            ownerIndex = entry.outerIndex;
        }

        const TypeSchema& schema = owner.Schema();
        const auto refuse = [&]() noexcept {
            return FailAsset<void>(failure, AssetDiagnosticCode::UnsupportedVersion,
                                   ErrorCode::Unsupported, asset,
                                   static_cast<uint32>(PackageSectionKind::Exports), index + 1);
        };
        if (declared) {
            if (!Declares(schema, entry.subobjectId)) {
                Log::Error(LogPackageSubobjects,
                           "Asset {Asset} cannot be opened: it stores the subobject {Name}, which "
                           "the class {Type} no longer declares",
                           asset, entry.name, SchemaText(schema.name));
                return refuse();
            }

            continue;
        }

        if (schema.subobjects.IsEmpty()) {
            continue;
        }

        auto taken = FindSameName(allocator_, schema, entry.name);
        if (!taken) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, taken.Error(), asset);
        }

        if (!taken.Value().IsEmpty()) {
            Log::Error(LogPackageSubobjects,
                       "Asset {Asset} cannot be opened: its object {Name} has the same name as the "
                       "subobject {Declared} that the class {Type} declares now",
                       asset, entry.name, taken.Value(), SchemaText(schema.name));
            return refuse();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
