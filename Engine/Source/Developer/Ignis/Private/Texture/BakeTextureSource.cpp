#include "BakeTextureSource.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureBuildPrepare.h>
#include <TextureTools/TextureCook.h>

namespace rocks::bake_texture {

namespace bake_texture_source_file {

namespace {

using material::IrTextureKind;

IrTextureKind KindOf(TextureDimension dimension) noexcept {
    switch (dimension) {
    case TextureDimension::TextureCube:
        return IrTextureKind::TextureCube;
    case TextureDimension::Texture2DArray:
        return IrTextureKind::Texture2DArray;
    case TextureDimension::TextureCubeArray:
        return IrTextureKind::TextureCubeArray;
    case TextureDimension::Volume:
        return IrTextureKind::Texture3D;
    case TextureDimension::Texture2D:
        break;
    }

    return IrTextureKind::Texture2D;
}

// object의 바깥 끝 패키지의 id를 package에 적고 연다(이미 열려 있으면 그대로다).
Result<void> OpenPackageOf(EditorPackageSet& packages, ObjectHandle object,
                           AssetId& package) noexcept {
    auto id = OutermostPackageId(packages.Registry(), packages.Access(), object);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    package = id.Value();
    if (package.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto opened = packages.Open(package);
    return opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
}

bool HasSource(const TextureSource& source) noexcept {
    return source.format != TextureSourceFormat::Invalid && !source.bulk.IsEmpty() &&
           source.bulk.rawBytes != 0;
}

// 쿠킹 데이터만 있는 텍스처다: 저장된 mip 전부를 쓴다(사슬의 mip 0은 저장된 첫 mip).
Result<void> DescribeCooked(const TexturePlatformData& data, BakeTextureSource& out) noexcept {
    if (data.mips.IsEmpty()) {
        out.failure.missing = true;
        out.failure.Set();
        return Result<void>::Success();
    }

    const bool volume = data.dimension == TextureDimension::Volume;
    const TextureMipData& top = data.mips[0];
    out.cooked = true;
    out.kind = KindOf(data.dimension);
    out.sizeX = top.sizeX;
    out.sizeY = top.sizeY;
    out.sizeZ = volume ? top.sizeZ : 1;
    out.slices = volume ? 1 : data.numSlices;
    out.mips = static_cast<uint32>(data.mips.Size());
    out.format = static_cast<graphics::PixelFormat>(data.pixelFormat);
    out.sampler = MakeBakeTextureSampler(data.sampler, out.format);

    out.platform.dimension = data.dimension;
    out.platform.pixelFormat = data.pixelFormat;
    out.platform.srgb = data.srgb;
    out.platform.swizzleR = data.swizzleR;
    out.platform.swizzleG = data.swizzleG;
    out.platform.swizzleB = data.swizzleB;
    out.platform.swizzleA = data.swizzleA;
    out.platform.sizeX = data.sizeX;
    out.platform.sizeY = data.sizeY;
    out.platform.sizeZ = data.sizeZ;
    out.platform.numMips = data.numMips;
    out.platform.numSlices = data.numSlices;
    out.platform.tailBulk = data.tailBulk;
    out.platform.residentTailMips = data.residentTailMips;
    out.platform.sampler = data.sampler;
    return out.platform.mips.TryAppend(data.mips.View());
}

// 합성 참조 원본을 기술한다. 참조 원본이 없으면 TextureTools가 합성을 끈다. 어느 쪽이든 읽은
// 패키지를 남긴다(원본이 생기면 결과가 달라진다).
Result<void> DescribeComposite(EditorPackageSet& packages, TextureBuildPreparation& prepared,
                               BakeTextureSource& out) noexcept {
    if (auto opened = OpenPackageOf(packages, prepared.composite, out.compositePackage); !opened) {
        return out.failure.Report(opened.Error(), AssetDiagnosticCode::MissingDependency);
    }

    if (auto described = DescribeTextureComposite(packages.Registry(), packages.Access(), prepared);
        !described) {
        return out.failure.Report(described.Error(), prepared.failureCode);
    }

    if (prepared.settings.compositeMode != TextureCompositeMode::Disabled) {
        out.composite = true;
        out.compositeBulk = prepared.compositeBulk;
    }

    return Result<void>::Success();
}

// 원본이 있는 텍스처다: 유효 설정·크기·샘플러를 쿠킹과 같은 함수로 정한다.
Result<void> DescribeBuild(Allocator& allocator, EditorPackageSet& packages,
                           const TargetProfile& profile, ObjectHandle texture,
                           BakeTextureSource& out) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    TextureBuildPreparation prepared;
    if (auto done = PrepareTextureBuild(allocator, registry, access, texture, profile, prepared);
        !done) {
        return out.failure.Report(done.Error(), prepared.failureCode);
    }

    if (prepared.settings.compositeMode != TextureCompositeMode::Disabled) {
        if (auto described = DescribeComposite(packages, prepared, out);
            !described || out.failure.failed) {
            return described;
        }
    }

    TextureLinearInfo info;
    TextureBuildFailure failure;
    if (auto described = DescribeTextureLinear(prepared.settings, info, failure); !described) {
        return out.failure.Report(described.Error(), failure.code);
    }

    auto borrowed = registry.Resolve<Texture>(access, texture);
    if (!borrowed) {
        return out.failure.Report(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return out.failure.Report(value.Error());
    }

    // 네 채널 형식끼리의 선택(알파 판정)은 Border 색을 바꾸지 않으므로 알파 없음으로 묻는다.
    const Texture& resolved = *value.Value();
    out.format = TextureBuildOutput(prepared.settings, false).pixelFormat;
    out.sampler = MakeBakeTextureSampler(
        TextureCookSampler(resolved, prepared.dimension, prepared.group), out.format);
    out.kind = KindOf(prepared.dimension);
    out.settings = prepared.settings;
    out.sizeX = info.sizeX;
    out.sizeY = info.sizeY;
    out.sizeZ = info.sizeZ;
    out.slices = info.numSlices;
    const bool onlyFirst = TextureKeepsOnlyFirstMip(
        TextureEffectiveMipLoad(resolved.mipLoadOptions, prepared.group), prepared.dimension,
        info.cookedSizeX, info.cookedSizeY, info.cookedMips);
    out.mips = onlyFirst ? 1 : info.numMips;
    return Result<void>::Success();
}

} // namespace

} // namespace bake_texture_source_file

material::MaterialTextureExtent BakeTextureSource::Extent() const noexcept {
    const bool array = kind == material::IrTextureKind::Texture2DArray;
    return material::MaterialTextureExtent{sizeX, sizeY, array ? slices : sizeZ};
}

Result<void> DescribeBakeTexture(Allocator& allocator, EditorPackageSet& packages,
                                 const TargetProfile& profile, ObjectHandle texture,
                                 BakeTextureSource& out) noexcept {
    using namespace bake_texture_source_file;
    out = BakeTextureSource(allocator);
    if (auto opened = OpenPackageOf(packages, texture, out.package); !opened) {
        return out.failure.Report(opened.Error());
    }

    {
        // 빌린 값은 이 구간에서만 쓴다(아래 단계가 다른 패키지를 열 수 있다).
        auto borrowed = packages.Registry().Resolve<Texture>(packages.Access(), texture);
        if (!borrowed) {
            return out.failure.Report(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return out.failure.Report(value.Error());
        }

        const Texture& resolved = *value.Value();
        if (!HasSource(resolved.source)) {
            return DescribeCooked(resolved.platformData, out);
        }

        out.sourceBulk = resolved.source.bulk;
    }

    return DescribeBuild(allocator, packages, profile, texture, out);
}

} // namespace rocks::bake_texture
