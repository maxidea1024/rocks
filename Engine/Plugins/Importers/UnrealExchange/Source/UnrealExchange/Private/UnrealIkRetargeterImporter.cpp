#include "ExchangeImporterCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <UnrealExchange/ExchangePoseRetarget.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealIkRetargeterImporter.h>

// 교환 IK 리타기터 A2f 임포터다(Docs/Design/UnrealExchange 26.6절, 10.6절 5–7번).

namespace rocks {

namespace unreal_ik_retargeter_import {

inline constexpr LogCategory LogUnrealIkRetargeterImport{"UnrealIkRetargeterImport"};

constexpr Guid ImporterId{0x58e208eba73643c3ull, 0x84bb29073928934cull};
constexpr uint32 ImporterVersion = 1;
// 잘못의 설명과 자리가 넉넉히 들어가는 크기다.
constexpr usize IssueBytes = 192;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr auto RigRow = static_cast<uint64>(ExchangePoseRetargetRow::Rigs);

// 리타깃의 잘못을 알린다. UE에서도 쉬던 op일 수 있어 실패로 보지 않는다.
Result<void> LogIssues(AssetImportContext& context, ObjectHandle retarget,
                       StringView path) noexcept {
    ObjectRegistry& registry = context.Registry();
    Array<PoseRetargetIssue> issues(registry.ObjectAllocator());
    if (auto checked = ValidatePoseRetarget(registry, context.Access(), retarget, issues);
        !checked) {
        return checked;
    }

    for (const PoseRetargetIssue& issue : issues) {
        StringBuilder<IssueBytes> text(registry.ObjectAllocator());
        AppendPoseRetargetIssue(issue, text);
        Log::Warning(LogUnrealIkRetargeterImport, "Unreal retargeter {Asset}: {Problem}", path,
                     text.View());
    }

    return Result<void>::Success();
}

// 리타깃이 쓰는 rig를 모두 연다. rig가 아닌 에셋이면 실패로 끝낸다.
Result<void> OpenRigs(AssetImportContext& context, Array<ExchangeRetargetRig>& rigs) noexcept {
    ObjectRegistry& registry = context.Registry();
    for (ExchangeRetargetRig& rig : rigs) {
        auto opened = context.OpenAsset(rig.id);
        if (!opened) {
            return opened.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(opened.Error())
                       : context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound,
                                      RigRow);
        }

        rig.object = opened.Value();
        auto type = registry.AcquireType(context.Access(), rig.object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<IkRig>())) {
            return context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, RigRow);
        }
    }

    return Result<void>::Success();
}

} // namespace unreal_ik_retargeter_import

UnrealIkRetargeterImporter::UnrealIkRetargeterImporter() noexcept {
    using namespace unreal_ik_retargeter_import;
    info_.id = ImporterId;
    info_.name = UnrealIkRetargeterImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<PoseRetarget>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealIkRetargeterImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_ik_retargeter_import;
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::IKRetargeter, asset,
                                                        options);
        !read) {
        return read;
    }

    // 4·5. 리타기터 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 값을 모두 읽은 뒤에 출력에 쓴다.
    ExchangePoseRetargetInput input;
    input.asset = &asset;
    input.references = &options->references;
    input.registry = &registry;
    input.access = context.Access();
    ExchangePoseRetarget retarget(allocator);
    ExchangeMeshFailure failure;
    if (auto built = retarget.Build(input, failure); !built) {
        return exchange_detail::FailTranslation(context, failure.code, built.Error(),
                                                failure.detail);
    }

    if (auto warned = exchange_detail::ForwardSettingWarnings(context, retarget.Warnings());
        !warned) {
        return warned;
    }

    Array<ExchangeRetargetRig> rigs(allocator);
    if (auto collected = retarget.CollectRigs(rigs); !collected) {
        return collected;
    }

    if (auto opened = OpenRigs(context, rigs); !opened) {
        return opened;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto written = retarget.Write(registry, context.Access(), output.Value(), rigs.View());
        !written) {
        return written;
    }

    if (auto logged = LogIssues(context, output.Value(), asset.objectPath); !logged) {
        return logged;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
