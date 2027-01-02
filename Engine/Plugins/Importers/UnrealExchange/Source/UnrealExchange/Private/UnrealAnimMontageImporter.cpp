#include "ExchangeImporterCommon.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <AnimationTools/AnimationCompositionImport.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <UnrealExchange/ExchangeAnimMontageSettings.h>
#include <UnrealExchange/ExchangeAnimationComposition.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealAnimMontageImporter.h>

// 교환 AnimMontage A2f 임포터다(Docs/Design/UnrealExchange 21.6절, 21.9절, 10.6절
// 5–7번).

namespace rocks {

namespace unreal_anim_montage_import {

// 임포터 id·버전이다(21.6절).
constexpr Guid ImporterId{0xf3ab5bc93e8944c5ull, 0x8df9320b671a12f0ull};
constexpr uint32 ImporterVersion = 3;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

inline constexpr LogCategory LogUnrealAnimMontage{"UnrealAnimMontage"};

// text를 이름으로 옮기면 name인지다. 없는 이름은 어떤 것과도 다르다.
bool IsName(const NamePool& names, StringView text, Name name) noexcept {
    const auto found = names.TryFind(text);
    return found && found.Value() == name;
}

// UE의 자식은 이 설정들을 부모에서 복사하지 않고 자신의 값으로 재생한다. Rocks의 자식은 부모의 값을
// 쓰므로 다르면 알린다(21.9절). 견주는 값은 임포트한 부모다.
Result<void> WarnOwnSettings(AssetImportContext& context,
                             const AnimationCompositionImportSpec& spec, StringView path) noexcept {
    ObjectRegistry& registry = context.Registry();
    const NamePool* names = registry.Names();
    auto opened = context.OpenAsset(spec.parent);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto borrowed = registry.Resolve<AnimationComposition>(context.Access(), opened.Value());
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
    }

    auto value = borrowed.Value().Get();
    if (!value || names == nullptr) {
        return context.Fail(AssetDiagnosticCode::None,
                            value ? ErrorCode::InvalidArgument : value.Error(), 0);
    }

    // 쓸 수 없는 부모는 임포트 서비스가 알렸다. 그 필드는 비어 있어 견줄 값이 없다.
    const AnimationComposition& parent = *value.Value();
    if (IsChildAnimationComposition(parent)) {
        return Result<void>::Success();
    }

    using Row = ExchangeAnimMontageSettingRow;
    const struct {
        StringView name;
        Row row;
        bool isSame;
    } settings[] = {
        {"BlendModeIn", Row::BlendModeIn, spec.blendIn.mode == parent.blendIn.mode},
        {"BlendModeOut", Row::BlendModeOut, spec.blendOut.mode == parent.blendOut.mode},
        {"BlendProfileIn", Row::BlendProfileIn,
         IsName(*names, spec.blendIn.boneProfile, parent.blendIn.boneProfile)},
        {"BlendProfileOut", Row::BlendProfileOut,
         IsName(*names, spec.blendOut.boneProfile, parent.blendOut.boneProfile)},
        {"bEnableAutoBlendOut", Row::EnableAutoBlendOut, spec.autoBlendOut == parent.autoBlendOut},
        {"TimeStretchCurveName", Row::TimeStretchCurveName,
         IsName(*names, spec.timeStretchCurve, parent.timeStretchCurve)},
    };
    for (const auto& setting : settings) {
        if (setting.isSame) {
            continue;
        }

        Log::Warning(LogUnrealAnimMontage,
                     "Child AnimMontage {Path} plays with its own {Setting} in Unreal Engine; the "
                     "imported composition uses the value of its parent",
                     path, setting.name);
        if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedSetting,
                                       static_cast<uint64>(setting.row));
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

} // namespace unreal_anim_montage_import

UnrealAnimMontageImporter::UnrealAnimMontageImporter() noexcept {
    using namespace unreal_anim_montage_import;
    info_.id = ImporterId;
    info_.name = UnrealAnimMontageImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<AnimationComposition>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealAnimMontageImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_anim_montage_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::AnimMontage, asset,
                                                        options);
        !read) {
        return read;
    }

    // 4·5. AnimMontage 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 명세(21.6절).
    ExchangeAnimationCompositionInput input;
    input.asset = &asset;
    input.references = &options->references;
    input.registry = &context.Registry();
    input.access = context.Access();
    ExchangeAnimationComposition composition(allocator);
    ExchangeMeshFailure failure;
    if (auto built = composition.Build(input, failure); !built) {
        return failure.code == AssetDiagnosticCode::None
                   ? Result<void>::Failure(built.Error())
                   : context.Fail(failure.code, built.Error(), failure.detail);
    }

    for (const ExchangeSettingWarning& warning : composition.Warnings()) {
        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto imported = ImportAnimationComposition(context, output.Value(), composition.Spec());
        !imported) {
        return imported;
    }

    if (!composition.Spec().parent.IsNull()) {
        if (auto warned = WarnOwnSettings(context, composition.Spec(), asset.objectPath); !warned) {
            return warned;
        }
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
