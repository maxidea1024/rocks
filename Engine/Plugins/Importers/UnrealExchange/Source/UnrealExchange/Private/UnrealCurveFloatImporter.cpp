#include "ExchangeCurve.h"
#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeMeshSettingTables.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <UnrealExchange/UnrealCurveFloatImporter.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>

// 교환 스칼라 커브 A2f 임포터다(Docs/Design/UnrealExchange 21.3절, 10.6절 5–8번).

namespace rocks {

namespace unreal_curve_float_import {

using exchange_detail::Renamed;
using exchange_detail::Row;

// 임포터 id·버전이다(21.3절).
constexpr Guid ImporterId{0x4fb7884085e14aa0ull, 0x8d6143792c943281ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView CurveKey = "curve";

// UCurveFloat UPROPERTY 덤프의 키다(FloatCurve는 data에 있어 덤프에 없다).
constexpr ExchangeSettingRow SettingRows[] = {
    Renamed("bIsEventCurve", "eventCurve"),
    Row("AssetImportData", ExchangeSettingKind::Ignore),
};

} // namespace unreal_curve_float_import

UnrealCurveFloatImporter::UnrealCurveFloatImporter() noexcept {
    using namespace unreal_curve_float_import;
    info_.id = ImporterId;
    info_.name = UnrealCurveFloatImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<FloatCurveAsset>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealCurveFloatImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_curve_float_import;
    Allocator& allocator = context.Registry().ObjectAllocator();
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read =
            exchange_detail::ReadImportDocument(context, ExchangeClass::CurveFloat, asset, options);
        !read) {
        return read;
    }

    // 커브 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 커브는 출력을 만들기 전에 읽는다(형식 위반이면 출력이 없다).
    TangentCurve curve(allocator);
    if (auto read = exchange_detail::ReadExchangeCurve(asset.data.Find(CurveKey), allocator, curve);
        !read) {
        return exchange_detail::FailImport(context, AssetDiagnosticCode::CorruptBundle,
                                           read.Error());
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    {
        auto borrowed =
            context.Registry().ResolveForWrite<FloatCurveAsset>(context.Access(), output.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        value.Value()->curve = Move(curve);
        // 설정 덤프에 없으면 기본값이다(재임포트가 옛 값을 남기지 않게).
        value.Value()->eventCurve = false;
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, Span<const ExchangeSettingRow>(SettingRows), output.Value(),
            allocator);
        !applied) {
        return applied;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
