#include "ExchangeImporterCommon.h"
#include "ExchangeMeshSettingTables.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>

#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealParameterCollectionImporter.h>

// 교환 파라미터 컬렉션 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3a 5).

namespace rocks {

namespace unreal_parameter_collection_import {

// 임포터 id·버전이다(UX4b1b3a 5).
constexpr Guid ImporterId{0x7c21d9e4a5f34b08ull, 0xb61e3a90d4c27f51ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

// UE FCollectionScalarParameter·FCollectionVectorParameter → Scalar·VectorCollectionParameter.
constexpr ExchangeSettingRow ParameterMembers[] = {
    exchange_detail::Renamed("ParameterName", "name"),
    ExchangeSettingRow{"Id", ExchangeSettingKind::Guid, 0, nullptr, 0, StringView(), "id"},
    exchange_detail::Row("DefaultValue"),
};

// UE TMap<FGuid, 값> 덤프 원소 `{key, value}` → `{parameterId, value}`.
constexpr ExchangeSettingRow BaseOverrideMembers[] = {
    ExchangeSettingRow{"key", ExchangeSettingKind::Guid, 0, nullptr, 0, StringView(),
                       "parameterId"},
    exchange_detail::Row("value"),
};

template <usize Count>
constexpr ExchangeSettingRow ArrayRow(StringView key, const ExchangeSettingRow (&members)[Count],
                                      StringView rocksKey) noexcept {
    return ExchangeSettingRow{
        key, ExchangeSettingKind::StructArray, 0, members, Count, StringView(), rocksKey};
}

// 설정 행 표다(UX4b1b3a 5).
constexpr ExchangeSettingRow CollectionRows[] = {
    ArrayRow("ScalarParameters", ParameterMembers, "scalars"),
    ArrayRow("VectorParameters", ParameterMembers, "vectors"),
    exchange_detail::Row("Base", ExchangeSettingKind::Reference),
    ArrayRow("ScalarParameterBaseOverrides", BaseOverrideMembers, "scalarBaseOverrides"),
    ArrayRow("VectorParameterBaseOverrides", BaseOverrideMembers, "vectorBaseOverrides"),
    // 파생 값이다(UE 상태 id).
    exchange_detail::Row("StateId", ExchangeSettingKind::Ignore),
    exchange_detail::Row("BaseStateId", ExchangeSettingKind::Ignore),
};

// 파라미터 배열 원소 모양 검사다(UX4b1b3a 5): 원소는 ParameterName 문자열·Id 객체를 가진
// 객체다(UE는 모든 UPROPERTY를 덤프한다 — 빠지면 Id가 조용히 0이 되지 않게 CorruptBundle). 어긋난
// 원소 번호를 돌려준다(없으면 NoElement).
constexpr usize NoElement = NumericLimits<usize>::Max();
constexpr StringView ParameterArrayKeys[] = {"ScalarParameters", "VectorParameters"};

usize FindBadElement(const ExchangeAsset& asset) noexcept {
    for (const StringView& key : ParameterArrayKeys) {
        const JsonValue items = asset.settings.Find(key);
        if (!items.IsValid()) {
            continue;
        }

        if (!items.IsArray()) {
            return 0;
        }

        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            if (!item.IsObject() || !item.Find("ParameterName").IsString() ||
                !item.Find("Id").IsObject()) {
                return index;
            }
        }
    }

    return NoElement;
}

} // namespace unreal_parameter_collection_import

UnrealParameterCollectionImporter::UnrealParameterCollectionImporter() noexcept {
    using namespace unreal_parameter_collection_import;
    info_.id = ImporterId;
    info_.name = UnrealParameterCollectionImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<ParameterCollection>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealParameterCollectionImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_parameter_collection_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(
            context, ExchangeClass::MaterialParameterCollection, asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(컬렉션 문서는 blob이 없다 — 쓰지 않는 blob 원본을 거부하려고 모은다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    if (const usize bad = FindBadElement(asset); bad != NoElement) {
        return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, bad);
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 재임포트도 새 임포트와 같은 결과다(덤프에 없는 칸이 옛 값을 남기지 않게).
    {
        auto borrowed = context.Registry().ResolveForWrite<ParameterCollection>(context.Access(),
                                                                                output.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        ParameterCollection& collection = *pointer.Value();
        collection.scalars.Clear();
        collection.vectors.Clear();
        collection.scalarBaseOverrides.Clear();
        collection.vectorBaseOverrides.Clear();
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, Span<const ExchangeSettingRow>(CollectionRows),
            output.Value(), allocator);
        !applied) {
        return applied;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
