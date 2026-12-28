#include "ExchangeImporterCommon.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRigTemplate.h>
#include <UnrealExchange/ExchangeIkRig.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealIkRigImporter.h>

// 교환 IK rig A2f 임포터다(Docs/Design/UnrealExchange 25.6절, 10.6절 5–7번).

namespace rocks {

namespace unreal_ik_rig_import {

inline constexpr LogCategory LogUnrealIkRigImport{"UnrealIkRigImport"};

constexpr Guid ImporterId{0xe65ed8d0dc5e40ffull, 0xb928778e5a24966bull};
constexpr uint32 ImporterVersion = 1;
// 잘못이 있는 칸의 글자가 넉넉히 들어가는 크기다.
constexpr usize IssuePlaceBytes = 96;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

// rig의 잘못을 알린다. UE에서도 쓰지 못하던 솔버일 수 있어 실패로 보지 않는다.
Result<void> LogIssues(AssetImportContext& context, ObjectHandle rig, StringView path) noexcept {
    ObjectRegistry& registry = context.Registry();
    Array<IkRigIssue> issues(registry.ObjectAllocator());
    if (auto checked = ValidateIkRig(registry, context.Access(), rig, issues); !checked) {
        return checked;
    }

    for (const IkRigIssue& issue : issues) {
        StringBuilder<IssuePlaceBytes> place(registry.ObjectAllocator());
        AppendIkRigIssuePlace(issue, place);
        Log::Warning(LogUnrealIkRigImport, "Unreal IK rig {Asset}: {Problem} ({Place})", path,
                     DescribeIkRigIssue(issue.kind), place.View());
    }

    return Result<void>::Success();
}

} // namespace unreal_ik_rig_import

UnrealIkRigImporter::UnrealIkRigImporter() noexcept {
    using namespace unreal_ik_rig_import;
    info_.id = ImporterId;
    info_.name = UnrealIkRigImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<IkRig>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealIkRigImporter::Import(AssetImportContext& context) noexcept {
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::IKRigDefinition,
                                                        asset, options);
        !read) {
        return read;
    }

    // 4·5. IK rig 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 값을 모두 읽은 뒤에 출력에 쓴다.
    ExchangeIkRigInput input;
    input.asset = &asset;
    input.references = &options->references;
    input.registry = &registry;
    input.access = context.Access();
    ExchangeIkRig rig(allocator);
    ExchangeMeshFailure failure;
    if (auto built = rig.Build(input, failure); !built) {
        return exchange_detail::FailTranslation(context, failure.code, built.Error(),
                                                failure.detail);
    }

    if (auto warned = exchange_detail::ForwardSettingWarnings(context, rig.Warnings()); !warned) {
        return warned;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto written = rig.Write(registry, context.Access(), output.Value()); !written) {
        return written;
    }

    if (auto logged = unreal_ik_rig_import::LogIssues(context, output.Value(), asset.objectPath);
        !logged) {
        return logged;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
