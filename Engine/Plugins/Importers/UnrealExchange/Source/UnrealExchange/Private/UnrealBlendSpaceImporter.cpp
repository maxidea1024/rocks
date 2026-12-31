#include "ExchangeImporterCommon.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationTools/AnimationBlendImport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <UnrealExchange/ExchangeAnimationBlend.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealBlendSpaceImporter.h>

// 교환 Blend Space A2f 임포터다(Docs/Design/UnrealExchange 23.6절, 10.6절 5–7번).

namespace rocks {

namespace unreal_blend_space_import {

// 임포터 id·버전이다(23.6절).
constexpr Guid ImporterId{0x013caa30f104410dull, 0xaa8865329a7e3e3eull};
constexpr uint32 ImporterVersion = 2;
constexpr ExchangeClass Classes[] = {ExchangeClass::BlendSpace, ExchangeClass::BlendSpace1D,
                                     ExchangeClass::AimOffsetBlendSpace,
                                     ExchangeClass::AimOffsetBlendSpace1D};
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

} // namespace unreal_blend_space_import

UnrealBlendSpaceImporter::UnrealBlendSpaceImporter() noexcept {
    using namespace unreal_blend_space_import;
    info_.id = ImporterId;
    info_.name = UnrealBlendSpaceImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<AnimationBlend>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealBlendSpaceImporter::Import(AssetImportContext& context) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(
            context, Span<const ExchangeClass>(unreal_blend_space_import::Classes), asset, options);
        !read) {
        return read;
    }

    // 4·5. Blend Space 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 명세(23.6절).
    ExchangeAnimationBlendInput input;
    input.asset = &asset;
    input.references = &options->references;
    input.registry = &context.Registry();
    input.access = context.Access();
    ExchangeAnimationBlend blend(allocator);
    ExchangeMeshFailure failure;
    if (auto built = blend.Build(input, failure); !built) {
        return failure.code == AssetDiagnosticCode::None
                   ? Result<void>::Failure(built.Error())
                   : context.Fail(failure.code, built.Error(), failure.detail);
    }

    for (const ExchangeSettingWarning& warning : blend.Warnings()) {
        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto imported = ImportAnimationBlend(context, output.Value(), blend.Spec()); !imported) {
        return imported;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
