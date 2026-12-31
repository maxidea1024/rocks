#include <TextureTools/TextureBuildPrepare.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/TextureSettingsCheck.h>
#include <TextureTools/TextureCook.h>
#include <TextureTools/TextureFormatSelect.h>

// 텍스처 빌드 입력 준비다(Docs/Design/AssetSystem 12.13.1절 — 쿠킹 처리기 1–3단계와 합성 원본
// 기술을 옮겼다, TextureCook.cpp가 이 함수를 쓴다).
namespace rocks {

namespace {

// 유니티 빌드에서 같은 묶음의 이름과 부딪히지 않게 이름 있는 namespace에 둔다.
namespace texture_build_prepare {

// 객체 타입의 차원이다(Texture 파생 다섯과 그 파생 — 색 커브 atlas는 Texture2D, 아니면 false).
bool DimensionOf(const TypeLease& type, TextureDimension& out) noexcept {
    if (type.IsA(TypeIdOf<Texture2D>())) {
        out = TextureDimension::Texture2D;
    } else if (type.IsA(TypeIdOf<TextureCube>())) {
        out = TextureDimension::TextureCube;
    } else if (type.IsA(TypeIdOf<Texture2DArray>())) {
        out = TextureDimension::Texture2DArray;
    } else if (type.IsA(TypeIdOf<TextureCubeArray>())) {
        out = TextureDimension::TextureCubeArray;
    } else if (type.IsA(TypeIdOf<VolumeTexture>())) {
        out = TextureDimension::Volume;
    } else {
        return false;
    }

    return true;
}

Result<void> Fail(TextureBuildPreparation& out, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail = 0) noexcept {
    out.failureCode = code;
    out.failureDetail = detail;
    return Result<void>::Failure(error);
}

} // namespace texture_build_prepare

} // namespace

Result<void> PrepareTextureBuild(Allocator& allocator, ObjectRegistry& registry,
                                 const ObjectAccessContext& access, ObjectHandle texture,
                                 const TargetProfile& profile,
                                 TextureBuildPreparation& out) noexcept {
    using texture_build_prepare::Fail;
    out = TextureBuildPreparation{};

    // 1. 차원.
    auto type = registry.AcquireType(access, texture);
    if (!type) {
        return Fail(out, AssetDiagnosticCode::None, type.Error());
    }

    if (!texture_build_prepare::DimensionOf(type.Value(), out.dimension)) {
        return Fail(out, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    // 2. 설정 판정(12.8절).
    {
        Array<TextureSettingIssue> issues(allocator);
        if (auto checked = CheckTextureSettings(registry, access, texture, allocator, issues);
            !checked) {
            return Fail(out, AssetDiagnosticCode::None, checked.Error());
        }

        if (!issues.IsEmpty()) {
            const AssetDiagnosticCode code = issues[0].code;
            return Fail(out, code,
                        code == AssetDiagnosticCode::UnsupportedSetting
                            ? ErrorCode::Unsupported
                            : ErrorCode::InvalidArgument,
                        issues.Size());
        }
    }

    // 3. 유효 설정(텍스처 + LOD 그룹).
    TextureFilter filter = TextureFilter::Default;
    {
        auto borrowed = registry.Resolve<Texture>(access, texture);
        if (!borrowed) {
            return Fail(out, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Fail(out, AssetDiagnosticCode::None, value.Error());
        }

        const Texture& resolved = *value.Value();
        filter = resolved.filter;
        out.composite = resolved.compositeTexture.Handle();
        out.group = FindTextureLodGroup(profile, resolved.lodGroup);
        TextureLodGroupValues values;
        values.minLodSize = out.group.minLodSize;
        values.maxLodSize = out.group.maxLodSize;
        values.lodBias = out.group.lodBias;
        values.mipGenSettings = out.group.mipGenSettings;
        values.downscale = out.group.downscale;
        values.downscaleOptions = out.group.downscaleOptions;
        // 텍스처 PerPlatformFloat downscale은 프로필 id 이름으로 고른다(없는 이름이면 기본값).
        if (NamePool* names = registry.Names(); names != nullptr) {
            auto found = names->TryFind(profile.id.View());
            values.profile = found ? found.Value() : Name{};
        }

        TextureBuildResult built(allocator);
        if (auto made =
                ResolveTextureBuildSettings(resolved, out.dimension, values, out.settings, built);
            !made) {
            return Fail(out, built.failure.code, made.Error(), built.failure.detail);
        }
    }

    // 형식 선택 대상(12.17.5 4): 프로필 id의 플랫폼과 graphicsBackends. 프로필 검증을 거친 값이라
    // 모르는 이름은 없다(있으면 InvalidSetting).
    out.settings.norm16Supported = profile.textureNorm16Supported;
    out.settings.samplerPointFilter =
        TextureCookSamplerFilter(filter, out.group) == TextureSamplerFilter::Point;
    {
        auto platform = graphics::ParseGraphicsPlatformName(profile.id.View());
        if (!platform) {
            return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
        }

        out.settings.cookPlatform = static_cast<uint8>(platform.Value());
        out.settings.cookBackends = 0;
        for (const String& name : profile.graphicsBackends) {
            auto backend = graphics::ParseBackendName(name.View());
            if (!backend) {
                return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
            }

            out.settings.cookBackends |= TextureFormatBackendBit(backend.Value());
        }
    }

    // 형식을 고를 수 없는 대상이면 빌드 전에 실패한다(TD12 — 보장 대체 없음).
    if (TextureBuildOutput(out.settings, false).pixelFormat == graphics::PixelFormat::Unknown) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    out.settings.cookBackends);
    }

    return Result<void>::Success();
}

Result<void> DescribeTextureComposite(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      TextureBuildPreparation& prepared) noexcept {
    using texture_build_prepare::Fail;
    TextureBuildSettings& settings = prepared.settings;
    if (settings.compositeMode == TextureCompositeMode::Disabled) {
        return Result<void>::Success();
    }

    auto borrowed = registry.Resolve<Texture>(access, prepared.composite);
    if (!borrowed) {
        return Fail(prepared, AssetDiagnosticCode::MissingDependency, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(prepared, AssetDiagnosticCode::None, value.Error());
    }

    // 참조 원본이 없으면 UE와 같이 합성을 끈다(TDD 1333–1337).
    const Texture& referenced = *value.Value();
    const TextureSource& normal = referenced.source;
    if (normal.format == TextureSourceFormat::Invalid || normal.bulk.IsEmpty() ||
        normal.bulk.rawBytes == 0) {
        settings.compositeMode = TextureCompositeMode::Disabled;
        settings.compositePower = TextureBuildSettings{}.compositePower;
        prepared.compositeBulk = BulkDataRef{};
        return Result<void>::Success();
    }

    settings.compositeFormat = normal.format;
    settings.compositeSizeX = normal.sizeX;
    settings.compositeSizeY = normal.sizeY;
    // Cube·Array·Volume이 아닌 본 텍스처는 합성 원본의 첫 slice만 쓴다(UE
    // FTextureSourceData::Init — TextureDerivedDataTask.cpp 271–274).
    settings.compositeSlices =
        prepared.dimension == TextureDimension::Texture2D ? 1 : normal.numSlices;
    // 감마는 8비트 원본에만 뜻이 있다(UE GetFormatNeedsGammaSpace — 그 밖은 키를 나누지 않게 끈다).
    const bool gammaFormat = normal.format == TextureSourceFormat::G8 ||
                             normal.format == TextureSourceFormat::GA8 ||
                             normal.format == TextureSourceFormat::RGBA8;
    settings.compositeSrgb = gammaFormat && referenced.srgb != 0;
    settings.compositeLegacyGamma = settings.compositeSrgb && referenced.useLegacyGamma != 0;
    prepared.compositeBulk = normal.bulk;
    return Result<void>::Success();
}

} // namespace rocks
