#include <TextureTools/TextureCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetReflected.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/BulkStore.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Texture/Texture.generated.h>
#include <Texture/TextureBuildSettings.generated.h>
#include <Texture/TextureSettingsCheck.h>
#include <TextureTools/TextureBlockEncode.h>
#include <TextureTools/TextureFormatSelect.h>

#include "TextureBuildSteps.h"
#include "TextureImportInternal.h"

// 텍스처 쿠킹 처리기다(Docs/Design/AssetSystem 12.14절 — A5j1).
namespace rocks {

using graphics::IsValidPixelFormat;
using graphics::PixelFormatFromNumber;
using graphics::PixelFormatImageBytes;
namespace {

using reflection_text::AssignmentTarget;

// 너겟 머리 고정부(버전·PixelFormat·srgb·swizzle 넷·numSlices·mip 수)와 mip 항목 하나의 byte다.
constexpr usize CookHeaderFixedBytes = 4 + 4 + 1 + 4 + 4 + 4;
constexpr usize CookHeaderMipBytes = 4 * 3 + 8;
constexpr uint32 CookSwizzleCount = 4;

bool CookIsPowerOfTwo(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

uint32 CookHalf(uint32 value) noexcept {
    return value > 1 ? value >> 1 : 1u;
}

// 실패 진단을 채우고 error로 실패한다.
Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                      uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

// 처리기 경고를 문맥에 둔다(없으면 버린다). setting은 형식 경고의 대체 전 PixelFormat 번호다
// (PlatformFormatFallback — 12.17.5 4, 그 밖 0. EncoderUnavailable은 TC3부터 형식 선택이 내지
// 않는다). 할당 실패는 OutOfMemory다.
Result<void> CookWarn(const CookContext& context, AssetDiagnosticCode code,
                      uint32 setting = 0) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    const AssetId asset = context.entry != nullptr ? context.entry->id : AssetId{};
    return context.warnings->TryPushBack(
        CookDiagnostic{code, true, asset, {}, setting, ErrorCode::None});
}

// 객체 타입의 차원이다(Texture 파생 다섯과 그 파생 — 색 커브 atlas는 Texture2D, 아니면 false).
bool CookDimensionOf(const TypeLease& type, TextureDimension& out) noexcept {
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

bool CookIsCube(TextureDimension dimension) noexcept {
    return dimension == TextureDimension::TextureCube ||
           dimension == TextureDimension::TextureCubeArray;
}

// 빌드 밖에서 쓰는 텍스처 값 사본이다(Borrow를 오래 쥐지 않는다).
struct CookTextureFacts {
    TextureSource source;
    TextureGroup lodGroup = TextureGroup::World;
    TextureFilter filter = TextureFilter::Default;
    TextureMipLoadOptions mipLoadOptions = TextureMipLoadOptions::Default;
    TextureAvailability availability = TextureAvailability::GPU;
    bool neverStream = false;
    // 시네마틱 mip 수다(OnlyFirstMip이 남길 mip — 12.5.1절 7 SC2).
    int32 numCinematicMipLevels = 0;
    Guid compressionCacheId{};
    TextureSamplerSettings sampler;
    // 합성 참조 텍스처와 그 원본 bulk다(12.18 TP4 — 모드가 켜졌을 때만 뜻이 있다).
    ObjectHandle composite{};
    BulkDataRef compositeBulk{};
};

// 샘플러 주소·Border 색이다(12.14절 8번 — UE Texture.h 2033·TextureCubeArray.cpp 171–176·
// Texture2DArrayResource.cpp 21–23·VolumeTexture.h 92–94).
void CookSamplerAddress(const Texture& texture, TextureDimension dimension,
                        TextureSamplerSettings& out) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D: {
        const auto& typed = static_cast<const Texture2D&>(texture);
        out.addressU = typed.addressX;
        out.addressV = typed.addressY;
        out.addressW = TextureAddress::Wrap;
        out.borderColor = typed.borderColor;
        return;
    }
    case TextureDimension::Texture2DArray: {
        const auto& typed = static_cast<const Texture2DArray&>(texture);
        out.addressU = typed.addressX;
        out.addressV = typed.addressY;
        out.addressW = typed.addressZ;
        out.borderColor = typed.borderColor;
        return;
    }
    case TextureDimension::Volume: {
        const auto& typed = static_cast<const VolumeTexture&>(texture);
        out.addressU = typed.addressMode;
        out.addressV = typed.addressMode;
        out.addressW = typed.addressMode;
        out.borderColor = typed.borderColor;
        return;
    }
    case TextureDimension::TextureCube:
    case TextureDimension::TextureCubeArray:
        break;
    }

    out.addressU = TextureAddress::Clamp;
    out.addressV = TextureAddress::Clamp;
    out.addressW = TextureAddress::Clamp;
    out.borderColor = TextureBorderColor::TransparentBlack;
}

// 너겟 지역 키다(12.14절 5번 — 머리, TypeId, 빌드 버전, 원본 정체성, 유효 설정, 압축 기록 칸).
Result<ContentHash> CookLocalKey(const CookContext& context, TypeId type,
                                 const CookTextureFacts& facts,
                                 const TextureBuildSettings& settings) noexcept {
    auto lease = context.registry->Types().AcquireValueType(
        GeneratedType<TextureBuildSettings>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<ContentHash>::Failure(lease.Error());
    }

    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, TextureNuggetProcessorId, context.nuggets->ProjectGeneration());
    writer.WriteGuid(type);
    writer.WriteU32(TextureBuildVersion);
    const TextureSource& source = facts.source;
    writer.WriteDigest(source.bulk.hash);
    writer.WriteU64(source.bulk.rawBytes);
    writer.WriteI64(static_cast<int64>(source.format));
    writer.WriteU32(source.sizeX);
    writer.WriteU32(source.sizeY);
    writer.WriteU32(source.numSlices);
    writer.WriteU32(source.numMips);
    writer.WriteU32(source.numLayers);
    // 합성 참조 원본(12.18 TP4 — 원본 기술·감마는 설정 칸으로 들어간다).
    if (settings.compositeMode != TextureCompositeMode::Disabled) {
        writer.WriteDigest(facts.compositeBulk.hash);
        writer.WriteU64(facts.compositeBulk.rawBytes);
    }
    // 결과를 바꾸지 않는 칸은 사본에서 고정한다(12.14절 5번 — 경고는 너겟 밖에서 계산한다). 주소는
    // 커널 mip의 원본 밖 처리를 바꾸므로 고정하지 않는다(12.18 TP1). 대상 칸(플랫폼·backend·
    // norm16·샘플러 필터)은 형식으로만 결과에 닿으므로 고정하고, 두 후보 형식과 인코더 버전을 대신
    // 쓴다(12.17.5 4 — 출력이 같은 프로필은 너겟을 같이 쓴다).
    TextureBuildSettings keyed = settings;
    keyed.norm16Supported = true;
    keyed.samplerPointFilter = false;
    keyed.cookPlatform = 0;
    keyed.cookBackends = 0;
    // 압축 품질은 ASTC 블록 크기로만 결과에 닿고 그 크기는 후보 형식이 담는다(12.17.8 7 —
    // 데스크톱은 품질이 키를 바꾸지 않는다).
    keyed.compressionQuality = TextureCompressionQuality::Default;
    // LOD 그룹은 형식 선택에서 ColorLookupTable·Bokeh·IESLightProfile만 본다(그룹 값은 이미 다른
    // 칸에 풀려 있다 — 12.17.5 2).
    if (keyed.lodGroup != TextureGroup::ColorLookupTable && keyed.lodGroup != TextureGroup::Bokeh &&
        keyed.lodGroup != TextureGroup::IESLightProfile) {
        keyed.lodGroup = TextureGroup::World;
    }

    // 보정·chroma key 칸은 효과가 있을 때만 남긴다(12.18 TP2b): 보정이 필요 없으면(UE
    // NeedAdjustImageColors) Adjust* 여덟 칸을, chroma key가 꺼져 있으면 키 색·임계값을 기본값으로
    // 둔다. 하나라도 켜지면 경로 안의 정확 비교(!= 1)로 나머지 값도 적용되므로 칸마다 따로
    // 정규화하지 않는다(TCM 2682–2686).
    const TextureBuildSettings defaults{};
    if (!texture_build_detail::build_adjust::NeedAdjustColors(
            texture_build_detail::build_adjust::AdjustParamsFor(settings))) {
        keyed.adjustBrightness = defaults.adjustBrightness;
        keyed.adjustBrightnessCurve = defaults.adjustBrightnessCurve;
        keyed.adjustVibrance = defaults.adjustVibrance;
        keyed.adjustSaturation = defaults.adjustSaturation;
        keyed.adjustRGBCurve = defaults.adjustRGBCurve;
        keyed.adjustHue = defaults.adjustHue;
        keyed.adjustMinAlpha = defaults.adjustMinAlpha;
        keyed.adjustMaxAlpha = defaults.adjustMaxAlpha;
    }

    if (!keyed.chromaKey) {
        keyed.chromaKeyThreshold = defaults.chromaKeyThreshold;
        keyed.chromaKeyColor = defaults.chromaKeyColor;
    }

    // 합성(12.18 TP4): 꺼져 있으면 power·원본 기술은 결과를 바꾸지 않는다.
    if (keyed.compositeMode == TextureCompositeMode::Disabled) {
        keyed.compositePower = defaults.compositePower;
        keyed.compositeFormat = defaults.compositeFormat;
        keyed.compositeSizeX = defaults.compositeSizeX;
        keyed.compositeSizeY = defaults.compositeSizeY;
        keyed.compositeSlices = defaults.compositeSlices;
        keyed.compositeSrgb = defaults.compositeSrgb;
        keyed.compositeLegacyGamma = defaults.compositeLegacyGamma;
    }

    // Downscale(12.18 TP3): 버린 값은 경고 입력일 뿐이고(너겟 밖에서 계산), 1 이하(NaN 포함 — TCM
    // `> 1` 판정)는 옵션과 함께 결과를 바꾸지 않는다.
    keyed.ignoredDownscale = defaults.ignoredDownscale;
    // 거리장이 아니면 채널은 결과를 바꾸지 않는다(12.18 TP8).
    if (keyed.distanceFieldSpread == 0) {
        keyed.distanceFieldChannel = defaults.distanceFieldChannel;
    }

    if (!(keyed.downscale > 1.0f)) {
        keyed.downscale = defaults.downscale;
        keyed.downscaleOptions = defaults.downscaleOptions;
    }

    const AssignmentTarget target = AssignmentTarget::Value(
        *context.registry, context.access, lease.Value(), &keyed, *context.allocator);
    if (auto written = WriteReflected(writer, target); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    for (const bool alpha : {false, true}) {
        const graphics::PixelFormat format = TextureBuildOutput(settings, alpha).pixelFormat;
        const bool block =
            graphics::GetPixelFormatInfo(format).compression != graphics::PixelCompression::None;
        writer.WriteU32(graphics::PixelFormatNumber(format));
        // BC6H·BC7은 ISPC 감싸기 버전과 커널을 빌드한 ISPC 신원(판·타깃·인자 — 12.17.6 9), ASTC는
        // 감싸기 버전과 astcenc 신원, EAC R11은 RocksEac 버전을 쓴다(12.17.8 8).
        const TextureFormatEncoding encoding = TextureBuildOutput(settings, alpha).encoding;
        const bool ispc =
            encoding == TextureFormatEncoding::Bc6h || encoding == TextureFormatEncoding::Bc7;
        const bool astc = encoding == TextureFormatEncoding::Astc;
        writer.WriteU32(ispc                                        ? IspcBcEncoderVersion
                        : astc                                      ? AstcEncoderVersion
                        : encoding == TextureFormatEncoding::EacR11 ? RocksEacEncoderVersion
                        : block                                     ? RocksBcEncoderVersion
                                                                    : 0u);
        if (ispc) {
            writer.WriteString(IspcBcEncoderIdentity());
        } else if (astc) {
            writer.WriteString(AstcEncoderIdentity());
        }
    }

    writer.WriteGuid(facts.compressionCacheId);
    return writer.Finish();
}

// 적중 값을 받아들일 수 있으면 mips에 값 byte를 잇고 머리 형식에 맞는 알파 판정을 alpha에
// 쓴다(형식이 알파로 갈리는 AutoDXT만 되살린다 — BC7과 Android ASTC(Rgb·Rgba 배치)는 두 후보 형식이
// 같아 늘 false다. alpha는 경고 계산에만 쓰고 그 경고는 알파와 무관하다, 12.17.6 9·12.17.8 6)
// (12.14절 6번·12.17.5 4 — 머리 형식이 두 후보 중 하나여야 한다, 아니면 false로 미적중으로 다룬다).
// 오류는 할당 실패뿐이다.
Result<bool> CookAcceptHit(const NuggetCacheGetResult& got, const TextureBuildSettings& settings,
                           Allocator& allocator, Array<TextureCookMip>& mips,
                           bool& alpha) noexcept {
    mips.Clear();
    if (got.values.IsEmpty() || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    TextureNuggetHeader header(allocator);
    if (auto read = ReadTextureNuggetHeader(got.values[0].bytes.View(), header); !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    const TextureBuildOutputInfo opaque = TextureBuildOutput(settings, false);
    const TextureBuildOutputInfo transparent = TextureBuildOutput(settings, true);
    alpha = header.output.pixelFormat != opaque.pixelFormat &&
            header.output.pixelFormat == transparent.pixelFormat;
    const TextureBuildOutputInfo& expected = alpha ? transparent : opaque;
    const bool volume = settings.dimension == TextureDimension::Volume;
    const uint32 slices = volume ? 1u : settings.numSlices;
    bool same = got.values.Size() == header.mips.Size() + 1 &&
                header.output.pixelFormat == expected.pixelFormat &&
                header.output.srgb == expected.srgb && header.numSlices == slices;
    // 거리장 메타는 spread와 mip 0 크기에서 되살린다(12.18 TP8) — mip 0이 둘레 여백보다 커야 한다.
    if (same && settings.distanceFieldSpread != 0) {
        const uint64 margin = uint64{settings.distanceFieldSpread} * 2;
        same = header.mips.Size() == 1 && header.mips[0].sizeX > margin &&
               header.mips[0].sizeY > margin;
    }
    for (uint32 channel = 0; same && channel < CookSwizzleCount; ++channel) {
        same = header.output.swizzle[channel] == expected.swizzle[channel];
    }

    if (!same) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = mips.TryReserve(header.mips.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize index = 0; index < header.mips.Size(); ++index) {
        const TextureNuggetMip& mip = header.mips[index];
        if (index == 0) {
            same = mip.sizeX != 0 && mip.sizeY != 0 && mip.sizeZ != 0 && (volume || mip.sizeZ == 1);
        } else {
            const TextureNuggetMip& upper = header.mips[index - 1];
            same = mip.sizeX == CookHalf(upper.sizeX) && mip.sizeY == CookHalf(upper.sizeY) &&
                   mip.sizeZ == (volume ? CookHalf(upper.sizeZ) : 1u);
        }

        // byte 수는 형식 크기 × 깊이 × slice다(넘침이면 손상으로 본다).
        const uint64 image = PixelFormatImageBytes(header.output.pixelFormat, mip.sizeX, mip.sizeY);
        const uint64 layers = uint64{mip.sizeZ} * slices;
        const NuggetValue& value = got.values[index + 1];
        same = same && image != 0 && layers <= NumericLimits<uint64>::Max() / image &&
               mip.byteSize == image * layers && value.bytes.Size() == mip.byteSize &&
               value.id == NuggetSccValueId(0, static_cast<uint32>(index + 1));
        if (!same) {
            mips.Clear();
            return Result<bool>::Success(false);
        }

        (void)mips.TryPushBack(TextureCookMip{mip.sizeX, mip.sizeY, mip.sizeZ, value.bytes.View()});
    }

    // 사슬 끝: NoMipmaps면 mip 하나, 아니면 1×1(×1)까지다(빌드는 위 mip만 버린다 — 잘린 사슬을
    // 거른다).
    const TextureCookMip& last = mips[mips.Size() - 1];
    const bool complete = settings.mipGenSettings == TextureMipGenSettings::NoMipmaps
                              ? mips.Size() == 1
                              : last.sizeX == 1 && last.sizeY == 1 && last.sizeZ == 1;
    if (!complete) {
        mips.Clear();
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

// 두 결과가 byte까지 같은지다(verify — 머리와 mip마다).
bool CookSameResult(Span<const uint8> leftHeader, Span<const TextureCookMip> left,
                    Span<const uint8> rightHeader, Span<const TextureCookMip> right) noexcept {
    if (leftHeader.Size() != rightHeader.Size() || left.Size() != right.Size() ||
        !platform::MemoryEquals(leftHeader.Data(), rightHeader.Data(), leftHeader.Size())) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const Span<const uint8> a = left[index].bytes;
        const Span<const uint8> b = right[index].bytes;
        if (a.Size() != b.Size() || !platform::MemoryEquals(a.Data(), b.Data(), a.Size())) {
            return false;
        }
    }

    return true;
}

// 쿠킹 결과 하나다(빌드 결과 또는 적중 값 — mips의 byte는 그쪽 소유).
struct CookOutput {
    TextureBuildOutputInfo info;
    uint32 numSlices = 1;
    // 거리장 둘레 여백이다(12.18 TP8 — 0이면 거리장 아님, 설정 값).
    uint32 distanceFieldSpread = 0;
};

// floor(log2(value))·ceil(log2(value))다(UE FloorLog2·CeilLogTwo — 0은 0).
uint32 CookFloorLog2(uint32 value) noexcept {
    uint32 log = 0;
    for (; value > 1; value >>= 1) {
        ++log;
    }

    return log;
}

uint32 CookCeilLog2(uint32 value) noexcept {
    return value <= 1 ? 0 : CookFloorLog2(value - 1) + 1;
}

// OnlyFirstMip이 남길 쿠킹 mip 번호다(12.5.1절 7 SC2 — UE 쿠킹된 플랫폼의 CalculateLODBias
// TextureLODSettings.cpp 258–331: bias = NumCinematicMipLevels, WantedMaxLOD = Clamp(Clamp(TopLOD −
// bias, CeilLog2(MinLODSize), CeilLog2(MaxLODSize)), 0, TopLOD), 결과 bias = TopLOD − WantedMaxLOD,
// 그 뒤 Texture2D.cpp 790 min(·, N − 1)). BC는 남긴 mip의 각 축이 블록 4 이상이 되게 더 제한한다
// (렌더 계약 — RenderBase 6.5절, UE와 다른 점).
uint32 CookOnlyFirstMipIndex(uint32 topX, uint32 topY, uint32 numMips, int32 cinematic,
                             const TextureLodGroup& group, graphics::PixelFormat format) noexcept {
    const auto clamp = [](int64 value, int64 low, int64 high) noexcept {
        return value < low ? low : value < high ? value : high;
    };
    const int64 topLod = CookFloorLog2(topX > topY ? topX : topY);
    const int64 bias = cinematic > 0 ? cinematic : 0;
    const int64 minLod =
        CookCeilLog2(group.minLodSize > 0 ? static_cast<uint32>(group.minLodSize) : 0);
    const int64 maxLod =
        CookCeilLog2(group.maxLodSize > 0 ? static_cast<uint32>(group.maxLodSize) : 0);
    int64 wanted = clamp(topLod - bias, minLod, maxLod);
    wanted = clamp(wanted, 0, topLod);
    int64 index = topLod - wanted;
    index = index < 0 ? 0 : index;
    const int64 last = static_cast<int64>(numMips) - 1;
    index = index < last ? index : last;
    if (graphics::GetPixelFormatInfo(format).topLevelBlockAligned) {
        const uint32 smaller = topX < topY ? topX : topY;
        const int64 blockLimit = smaller >= 4 ? CookFloorLog2(smaller / 4) : 0;
        index = index < blockLimit ? index : blockLimit;
    }

    return static_cast<uint32>(index);
}

// platformData를 채운다(12.14절 7번). 스트리밍 mip은 mip마다 bulk, 상주 꼬리는 큰 mip부터 이은
// tail 하나다. tail은 bulk가 빌리므로 쓰기가 끝날 때까지 산다.
// 위 optional개 스트리밍 mip은 선택 sidecar 배치다(AssetSystem 21.1 7).
Result<void> CookFillPlatformData(TexturePlatformData& data, TextureDimension dimension,
                                  const CookOutput& output, Span<const TextureCookMip> mips,
                                  uint32 resident, uint32 optional,
                                  const TextureSamplerSettings& sampler,
                                  CookChainedBulkSource& bulk, Array<uint8>& tail) noexcept {
    const uint32 count = static_cast<uint32>(mips.Size());
    const uint32 streamed = count - resident;
    // 상주 꼬리: mip마다 16 byte 정렬 시작, 사이는 0(RenderBase 6.5절 — 마지막 뒤는 채우지 않는다).
    for (uint32 index = streamed; index < count; ++index) {
        const usize aligned = static_cast<usize>((tail.Size() + TextureTailMipAlignment - 1) &
                                                 ~(TextureTailMipAlignment - 1));
        if (auto padded = tail.TryResize(aligned); !padded) {
            return padded;
        }

        if (auto appended = tail.TryAppend(mips[index].bytes); !appended) {
            return appended;
        }
    }

    data.dimension = dimension;
    data.pixelFormat = static_cast<uint8>(output.info.pixelFormat);
    data.srgb = output.info.srgb;
    data.swizzleR = output.info.swizzle[0];
    data.swizzleG = output.info.swizzle[1];
    data.swizzleB = output.info.swizzle[2];
    data.swizzleA = output.info.swizzle[3];
    data.sizeX = mips[0].sizeX;
    data.sizeY = mips[0].sizeY;
    data.sizeZ = mips[0].sizeZ;
    data.numMips = count;
    data.numSlices = output.numSlices;
    data.residentTailMips = resident;
    data.sampler = sampler;
    // 거리장 메타(12.18 TP8): 원래 크기는 mip 0에서 둘레 여백을 뺀 크기다(빌드·적중 검사가 여백보다
    // 큰 mip 0을 보장한다).
    data.distanceField = TextureDistanceFieldMeta{};
    if (output.distanceFieldSpread != 0) {
        data.distanceField.spread = output.distanceFieldSpread;
        const uint64 margin = uint64{output.distanceFieldSpread} * 2;
        data.distanceField.contentSizeX = static_cast<uint32>(mips[0].sizeX - margin);
        data.distanceField.contentSizeY = static_cast<uint32>(mips[0].sizeY - margin);
    }

    // 앞 값이 남아 있어도 이번 mip만 둔다(되돌리기가 늘 기본값을 보장하지만 채우기가 그것에 기대지
    // 않는다).
    data.mips.Clear();
    if (auto reserved = data.mips.TryReserve(count); !reserved) {
        return reserved;
    }

    uint64 offset = 0;
    for (uint32 index = 0; index < count; ++index) {
        TextureMipData mip;
        mip.sizeX = mips[index].sizeX;
        mip.sizeY = mips[index].sizeY;
        mip.sizeZ = mips[index].sizeZ;
        mip.byteSize = mips[index].bytes.Size();
        if (index < streamed) {
            auto added =
                bulk.Add(mips[index].bytes, index < optional ? PackageBulkPlacement::Optional
                                                             : PackageBulkPlacement::Package);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            mip.bulk = added.Value();
        } else {
            offset = (offset + TextureTailMipAlignment - 1) & ~(TextureTailMipAlignment - 1);
            mip.tailOffset = offset;
            offset += mip.byteSize;
        }

        (void)data.mips.TryPushBack(mip);
    }

    auto added = bulk.Add(tail.View());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    data.tailBulk = added.Value();
    return Result<void>::Success();
}

// 에디터 객체의 platformData를 기본값으로 되돌린다(12.14절 9번 — 할당하지 않는다).
Result<void> CookResetPlatformData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle handle) noexcept {
    auto borrowed = registry.ResolveForWrite<Texture>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    TexturePlatformData& data = value.Value()->platformData;
    TexturePlatformData empty(data.mips.GetAllocator());
    data = Move(empty);
    return Result<void>::Success();
}

} // namespace

Result<void> WriteTextureNuggetHeader(const TextureBuildOutputInfo& output, uint32 numSlices,
                                      Span<const TextureCookMip> mips, Array<uint8>& out) noexcept {
    out.Clear();
    if (mips.IsEmpty() || mips.Size() > TextureNuggetMaxMips) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ByteWriter writer(out);
    writer.WriteU32LE(TextureNuggetHeaderVersion);
    writer.WriteU32LE(static_cast<uint32>(output.pixelFormat));
    writer.WriteU8(output.srgb ? 1 : 0);
    for (uint32 channel = 0; channel < CookSwizzleCount; ++channel) {
        writer.WriteU8(static_cast<uint8>(output.swizzle[channel]));
    }

    writer.WriteU32LE(numSlices);
    writer.WriteU32LE(static_cast<uint32>(mips.Size()));
    for (const TextureCookMip& mip : mips) {
        writer.WriteU32LE(mip.sizeX);
        writer.WriteU32LE(mip.sizeY);
        writer.WriteU32LE(mip.sizeZ);
        writer.WriteU64LE(mip.bytes.Size());
    }

    return writer.Status();
}

Result<void> ReadTextureNuggetHeader(Span<const uint8> bytes, TextureNuggetHeader& out) noexcept {
    out.mips.Clear();
    ByteReader reader(bytes);
    if (bytes.Size() < CookHeaderFixedBytes || reader.ReadU32LE() != TextureNuggetHeaderVersion) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto format = graphics::PixelFormatFromNumber(reader.ReadU32LE());
    const uint8 srgb = reader.ReadU8();
    if (!format || !IsValidPixelFormat(format.Value()) || srgb > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.output.pixelFormat = format.Value();
    out.output.srgb = srgb != 0;
    for (uint32 channel = 0; channel < CookSwizzleCount; ++channel) {
        const uint8 swizzle = reader.ReadU8();
        if (swizzle > static_cast<uint8>(TextureSwizzle::One)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.output.swizzle[channel] = static_cast<TextureSwizzle>(swizzle);
    }

    out.numSlices = reader.ReadU32LE();
    const uint32 count = reader.ReadU32LE();
    if (count == 0 || count > TextureNuggetMaxMips || out.numSlices == 0 ||
        bytes.Size() != CookHeaderFixedBytes + usize{count} * CookHeaderMipBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = out.mips.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        TextureNuggetMip mip;
        mip.sizeX = reader.ReadU32LE();
        mip.sizeY = reader.ReadU32LE();
        mip.sizeZ = reader.ReadU32LE();
        mip.byteSize = reader.ReadU64LE();
        (void)out.mips.TryPushBack(mip);
    }

    return reader.Failed() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                           : Result<void>::Success();
}

void TextureQualityMaxSizes(const TextureLodGroup& group, int32 (&out)[4]) noexcept {
    if (group.maxLodSizeLow == -1 && group.maxLodSizeMedium == -1 && group.maxLodSizeHigh == -1 &&
        group.maxLodSizeEpic == -1) {
        out[0] = out[1] = out[2] = out[3] = -1;
        return;
    }

    // UE 대체값(Low 없음 → OptionalMaxLODSize, 그것도 없으면 128).
    constexpr int32 FallbackLow = 128;
    const auto least = [](int32 a, int32 b) noexcept { return a < b ? a : b; };
    // 앞 등급의 2배다(int32를 넘으면 최댓값 — UE는 넘치지만 뒤에서 Epic으로 자르므로 같다).
    const auto twice = [](int32 size) noexcept {
        const int64 doubled = int64{size} * 2;
        return doubled > NumericLimits<int32>::Max() ? NumericLimits<int32>::Max()
                                                     : static_cast<int32>(doubled);
    };
    out[0] = group.maxLodSizeLow == -1 ? group.optionalMaxLodSize : group.maxLodSizeLow;
    if (out[0] == -1) {
        out[0] = FallbackLow;
    }

    out[1] = group.maxLodSizeMedium == -1 ? twice(out[0]) : group.maxLodSizeMedium;
    out[2] = group.maxLodSizeHigh == -1 ? twice(out[1]) : group.maxLodSizeHigh;
    out[3] = group.maxLodSizeEpic == -1 ? group.maxLodSize
                                        : least(group.maxLodSizeEpic, group.maxLodSize);
    out[2] = least(out[2], out[3]);
    out[1] = least(out[1], out[2]);
    out[0] = least(out[0], out[1]);
}

uint32 TextureOptionalMipCount(uint32 numMips, uint32 streamingMips, bool noMipmaps,
                               const TextureLodGroup& group, int32 qualityLevel) noexcept {
    if (noMipmaps || numMips == 0) {
        return 0;
    }

    int32 maxSize = group.optionalMaxLodSize;
    constexpr int32 QualityLevels = 4;
    if (qualityLevel >= 0 && qualityLevel < QualityLevels) {
        int32 sizes[QualityLevels];
        TextureQualityMaxSizes(group, sizes);
        if (sizes[qualityLevel] != -1) {
            maxSize = sizes[qualityLevel];
        }
    }

    const int64 ceilLog = CookCeilLog2(maxSize > 0 ? static_cast<uint32>(maxSize) : 0);
    const int64 optionalLod = ceilLog + 1 < int64{numMips} ? ceilLog + 1 : int64{numMips};
    int64 optional = int64{numMips} - (optionalLod - group.optionalLodBias);
    optional = optional < 0 ? 0 : optional;
    return optional < int64{streamingMips} ? static_cast<uint32>(optional) : streamingMips;
}

uint32 TextureResidentTailMips(uint32 numMips, bool streaming, graphics::PixelFormat pixelFormat,
                               uint32 topX, uint32 topY) noexcept {
    if (!streaming || numMips <= 1) {
        return numMips;
    }

    uint32 resident = numMips < TextureMinResidentMipCount ? numMips : TextureMinResidentMipCount;
    if (graphics::GetPixelFormatInfo(pixelFormat).topLevelBlockAligned) {
        if (!CookIsPowerOfTwo(topX) || !CookIsPowerOfTwo(topY)) {
            return numMips;
        }

        // UE FloorLog2(0) = 0(블록보다 작은 축 — 이미 R = numMips에 가깝다).
        const auto keep = [numMips](uint32 extent) noexcept {
            uint32 log = 0;
            for (uint32 blocks = extent / 4; blocks > 1; blocks >>= 1) {
                ++log;
            }

            return log >= numMips ? 0u : numMips - log;
        };
        const uint32 byX = keep(topX);
        const uint32 byY = keep(topY);
        resident = byX > resident ? byX : resident;
        resident = byY > resident ? byY : resident;
    }

    return resident;
}

TextureSamplerFilter TextureCookSamplerFilter(TextureFilter filter,
                                              const TextureLodGroup& group) noexcept {
    switch (filter) {
    case TextureFilter::Nearest:
        return TextureSamplerFilter::Point;
    case TextureFilter::Bilinear:
        return TextureSamplerFilter::Bilinear;
    case TextureFilter::Trilinear:
        return TextureSamplerFilter::Trilinear;
    case TextureFilter::Default:
        break;
    }

    // UE SetupGroup(TextureLODSettings.cpp 110–137)의 조합이다.
    const bool linearMip = group.mipFilter == TextureLodMipFilter::Linear;
    switch (group.minMagFilter) {
    case TextureLodMinMagFilter::Point:
        return TextureSamplerFilter::Point;
    case TextureLodMinMagFilter::Linear:
        return linearMip ? TextureSamplerFilter::Trilinear : TextureSamplerFilter::Bilinear;
    case TextureLodMinMagFilter::Aniso:
        break;
    }

    return linearMip ? TextureSamplerFilter::AnisotropicLinear
                     : TextureSamplerFilter::AnisotropicPoint;
}

Result<void> TextureCookProcessor::Cook(CookContext& context) const noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId assetId = context.entry->id;

    // 1. 대표 에셋과 차원.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    const TypeId typeId = type.Value().Id();
    TextureDimension dimension = TextureDimension::Texture2D;
    if (!CookDimensionOf(type.Value(), dimension)) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    // 2. 설정 판정(12.8절).
    {
        Array<TextureSettingIssue> issues(allocator);
        if (auto checked = CheckTextureSettings(registry, access, asset.Value(), allocator, issues);
            !checked) {
            return CookFail(context, AssetDiagnosticCode::None, checked.Error());
        }

        if (!issues.IsEmpty()) {
            const AssetDiagnosticCode code = issues[0].code;
            return CookFail(context, code,
                            code == AssetDiagnosticCode::UnsupportedSetting
                                ? ErrorCode::Unsupported
                                : ErrorCode::InvalidArgument,
                            issues.Size());
        }
    }

    // 3. 유효 설정(텍스처 + LOD 그룹)과 쿠킹 밖 값.
    CookTextureFacts facts;
    TextureLodGroup group;
    TextureBuildSettings settings;
    TextureBuildResult built(allocator);
    {
        auto borrowed = registry.Resolve<Texture>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const Texture& texture = *value.Value();
        facts.source = texture.source;
        facts.lodGroup = texture.lodGroup;
        facts.filter = texture.filter;
        facts.mipLoadOptions = texture.mipLoadOptions;
        facts.availability = texture.availability;
        facts.neverStream = texture.neverStream != 0;
        facts.numCinematicMipLevels = texture.numCinematicMipLevels;
        facts.compressionCacheId = texture.compressionCacheId;
        facts.composite = texture.compositeTexture.Handle();
        CookSamplerAddress(texture, dimension, facts.sampler);
        group = FindTextureLodGroup(*context.profile, facts.lodGroup);
        TextureLodGroupValues values;
        values.minLodSize = group.minLodSize;
        values.maxLodSize = group.maxLodSize;
        values.lodBias = group.lodBias;
        values.mipGenSettings = group.mipGenSettings;
        values.downscale = group.downscale;
        values.downscaleOptions = group.downscaleOptions;
        // 텍스처 PerPlatformFloat downscale은 프로필 id 이름으로 고른다(없는 이름이면 기본값).
        if (NamePool* names = context.registry->Names(); names != nullptr) {
            auto found = names->TryFind(context.profile->id.View());
            values.profile = found ? found.Value() : Name{};
        }
        if (auto resolved =
                ResolveTextureBuildSettings(texture, dimension, values, settings, built);
            !resolved) {
            return CookFail(context, built.failure.code, resolved.Error(), built.failure.detail);
        }
    }

    settings.norm16Supported = context.profile->textureNorm16Supported;
    facts.sampler.filter = TextureCookSamplerFilter(facts.filter, group);
    // 형식 선택 대상(12.17.5 4): 프로필 id의 플랫폼과 graphicsBackends. 프로필 검증을 거친 값이라
    // 모르는 이름은 없다(있으면 InvalidSetting).
    settings.samplerPointFilter = facts.sampler.filter == TextureSamplerFilter::Point;
    {
        auto platform = graphics::ParseGraphicsPlatformName(context.profile->id.View());
        if (!platform) {
            return CookFail(context, AssetDiagnosticCode::InvalidSetting,
                            ErrorCode::InvalidArgument);
        }

        settings.cookPlatform = static_cast<uint8>(platform.Value());
        settings.cookBackends = 0;
        for (const String& name : context.profile->graphicsBackends) {
            auto backend = graphics::ParseBackendName(name.View());
            if (!backend) {
                return CookFail(context, AssetDiagnosticCode::InvalidSetting,
                                ErrorCode::InvalidArgument);
            }

            settings.cookBackends |= TextureFormatBackendBit(backend.Value());
        }
    }

    // 음수 maxAniso는 프로파일 검증이 거른다(0 = 전역 값).
    facts.sampler.maxAniso = group.maxAniso > 0 ? static_cast<uint32>(group.maxAniso) : 0u;
    if (facts.source.bulk.IsEmpty() || facts.source.bulk.rawBytes == 0) {
        return CookFail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
    }

    // 합성 참조(12.18 TP4): 참조 패키지(Build 의존 — 열린 패키지의 EditorOnly 닫힘으로 이미
    // 열렸다)의 bulk 저장소와 원본 기술을 얻는다. 참조 원본이 없으면 UE와 같이 합성을 끈다(TDD
    // 1333–1337).
    PackageBulkSource* compositeSource = nullptr;
    if (settings.compositeMode != TextureCompositeMode::Disabled) {
        auto packageId = OutermostPackageId(registry, access, facts.composite);
        if (!packageId) {
            return CookFail(context, AssetDiagnosticCode::None, packageId.Error());
        }

        if (packageId.Value() == assetId) {
            compositeSource = context.bulkSource;
        } else if (!packageId.Value().IsNull() && context.dependencies != nullptr) {
            compositeSource = context.dependencies->BulkSource(packageId.Value());
            if (compositeSource == nullptr) {
                AssetDiagnostic failure;
                if (auto opened = context.dependencies->Open(packageId.Value(), &failure);
                    !opened) {
                    return CookFail(context, AssetDiagnosticCode::MissingDependency,
                                    opened.Error());
                }

                compositeSource = context.dependencies->BulkSource(packageId.Value());
            }
        }

        auto borrowed = registry.Resolve<Texture>(access, facts.composite);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::MissingDependency, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const Texture& referenced = *value.Value();
        const TextureSource& normal = referenced.source;
        if (normal.format == TextureSourceFormat::Invalid || normal.bulk.IsEmpty() ||
            normal.bulk.rawBytes == 0) {
            settings.compositeMode = TextureCompositeMode::Disabled;
            settings.compositePower = TextureBuildSettings{}.compositePower;
        } else {
            settings.compositeFormat = normal.format;
            settings.compositeSizeX = normal.sizeX;
            settings.compositeSizeY = normal.sizeY;
            // Cube·Array·Volume이 아닌 본 텍스처는 합성 원본의 첫 slice만 쓴다(UE
            // FTextureSourceData::Init — TextureDerivedDataTask.cpp 271–274).
            settings.compositeSlices =
                dimension == TextureDimension::Texture2D ? 1 : normal.numSlices;
            // 감마는 8비트 원본에만 뜻이 있다(UE GetFormatNeedsGammaSpace — 그 밖은 키를 나누지
            // 않게 끈다).
            const bool gammaFormat = normal.format == TextureSourceFormat::G8 ||
                                     normal.format == TextureSourceFormat::GA8 ||
                                     normal.format == TextureSourceFormat::RGBA8;
            settings.compositeSrgb = gammaFormat && referenced.srgb != 0;
            settings.compositeLegacyGamma =
                settings.compositeSrgb && referenced.useLegacyGamma != 0;
            facts.compositeBulk = normal.bulk;
        }
    }

    // 형식을 고를 수 없는 대상이면 쿠킹 전에 실패한다(TD12 — 보장 대체 없음).
    if (TextureBuildOutput(settings, false).pixelFormat == graphics::PixelFormat::Unknown) {
        return CookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                        settings.cookBackends);
    }

    // 5–6. 너겟 조회.
    NuggetCache* nuggets = context.nuggets;
    ContentHash sccKey{};
    NuggetCacheGetResult got(allocator);
    Array<TextureCookMip> hitMips(allocator);
    bool hit = false;
    bool hitAlpha = false;
    if (nuggets != nullptr) {
        auto localKey = CookLocalKey(context, typeId, facts, settings);
        if (!localKey) {
            return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
        }

        const NuggetSccMember member{assetId, localKey.Value()};
        auto key = NuggetSccKey(allocator, Span<const NuggetSccMember>(&member, 1), {});
        if (!key) {
            return CookFail(context, AssetDiagnosticCode::None, key.Error());
        }

        sccKey = key.Value();
        lastKey_ = sccKey;
        got = nuggets->GetSccMember(NuggetBucketTexture, sccKey, assetId);
        if (got.failed && nuggets->IsRequired()) {
            return CookFail(context, AssetDiagnosticCode::None,
                            got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = CookAcceptHit(got, settings, allocator, hitMips, hitAlpha);
            if (!accepted) {
                return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
            }

            hit = accepted.Value();
            // 받아들이지 못한 Record는 치운다(12.14절 6번 — 남기면 다시 만든 값의 Put이 늘
            // Conflict다).
            if (!hit) {
                auto rejected = nuggets->Reject(NuggetBucketTexture, sccKey, got.digest);
                if (!rejected && nuggets->IsRequired()) {
                    return CookFail(context, AssetDiagnosticCode::None, rejected.Error());
                }
            }
        }
    }

    // 미적중이거나 verify면 빌드한다.
    Array<TextureCookMip> builtMips(allocator);
    Array<uint8> builtHeader(allocator);
    if (!hit || context.verifyNuggets) {
        if (context.bulkSource == nullptr) {
            return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        // 합성 원본을 먼저 복사해 둔다(같은 저장소의 다음 ReadBulk가 span을 무효로 만들 수 있다).
        Array<uint8> compositePixels(allocator);
        const bool compositing = settings.compositeMode != TextureCompositeMode::Disabled;
        if (compositing) {
            // 참조 패키지 bulk가 없으면(패키지 밖 객체 등) 빌드할 수 없다 — 너겟 적중은 원본을 읽지
            // 않으므로 여기서만 요구한다.
            if (compositeSource == nullptr) {
                return CookFail(context, AssetDiagnosticCode::MissingDependency,
                                ErrorCode::NotFound);
            }

            auto normal = compositeSource->ReadBulk(facts.compositeBulk);
            if (!normal) {
                return CookFail(context, AssetDiagnosticCode::InvalidSource, normal.Error());
            }

            // 첫 compositeSlices slice만 쓴다(slice는 원본 bulk에서 차례로 이어진다).
            const uint64 used = TextureSourceTexelBytes(settings.compositeFormat) *
                                settings.compositeSizeX * settings.compositeSizeY *
                                settings.compositeSlices;
            if (used > normal.Value().Size()) {
                return CookFail(context, AssetDiagnosticCode::InvalidSource,
                                ErrorCode::CorruptData);
            }

            if (auto sized = compositePixels.TryResize(static_cast<usize>(used)); !sized) {
                return CookFail(context, AssetDiagnosticCode::None, sized.Error());
            }

            platform::MemoryCopy(compositePixels.Data(), normal.Value().Data(),
                                 static_cast<usize>(used));
        }

        auto read = context.bulkSource->ReadBulk(facts.source.bulk);
        if (!read) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource, read.Error());
        }

        ++builds_;
        // 블록 압축은 쿠킹의 scheduler로 나눠 실행한다(12.17.9 4 — 결과는 같다).
        const TextureBuildExecution execution{context.scheduler, context.scratch};
        const TextureCompositeSource composite{compositePixels.View()};
        if (auto done = BuildTexture(allocator, settings, read.Value(), built, execution,
                                     compositing ? &composite : nullptr);
            !done) {
            return CookFail(context, built.failure.code, done.Error(), built.failure.detail);
        }

        if (auto reserved = builtMips.TryReserve(built.mips.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (const TextureBuiltMip& mip : built.mips) {
            (void)builtMips.TryPushBack(
                TextureCookMip{mip.sizeX, mip.sizeY, mip.sizeZ, mip.bytes.View()});
        }

        TextureBuildOutputInfo info;
        info.pixelFormat = built.pixelFormat;
        info.srgb = built.srgb;
        for (uint32 channel = 0; channel < CookSwizzleCount; ++channel) {
            info.swizzle[channel] = built.swizzle[channel];
        }

        if (auto written =
                WriteTextureNuggetHeader(info, built.numSlices, builtMips.View(), builtHeader);
            !written) {
            return CookFail(context, AssetDiagnosticCode::None, written.Error());
        }

        if (hit && !CookSameResult(got.values[0].bytes.View(), hitMips.View(), builtHeader.View(),
                                   builtMips.View())) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }
    }

    // 7–8. 플랫폼 데이터(적중이면 적중 값, 아니면 빌드 결과 — verify 일치면 같은 byte다).
    const bool useBuilt = !builtMips.IsEmpty();
    const Span<const TextureCookMip> mips = useBuilt ? builtMips.View() : hitMips.View();
    CookOutput output;
    if (useBuilt) {
        output.info.pixelFormat = built.pixelFormat;
        output.info.srgb = built.srgb;
        for (uint32 channel = 0; channel < CookSwizzleCount; ++channel) {
            output.info.swizzle[channel] = built.swizzle[channel];
        }

        output.numSlices = built.numSlices;
    } else {
        output.info = TextureBuildOutput(settings, hitAlpha);
        output.numSlices = dimension == TextureDimension::Volume ? 1u : settings.numSlices;
    }

    output.distanceFieldSpread = settings.distanceFieldSpread;

    // 10. 경고(설정과 알파 판정으로 정한다 — 적중은 머리 형식에 맞는 알파라 미적중과 같다. BC7
    // 적중의 알파는 되살리지 못하지만 BC7 경고는 알파에 달려 있지 않다).
    {
        const bool alpha = useBuilt ? built.alphaTransparent : hitAlpha;
        TextureBuildWarning warnings[TextureBuildMaxWarnings];
        const usize warningCount = TextureBuildWarnings(settings, alpha, warnings);
        for (usize index = 0; index < warningCount; ++index) {
            if (auto warned = CookWarn(context, warnings[index].code,
                                       static_cast<uint32>(warnings[index].detail));
                !warned) {
                return warned;
            }
        }
    }

    const TextureMipLoadOptions mipLoad = facts.mipLoadOptions == TextureMipLoadOptions::Default
                                              ? group.mipLoadOptions
                                              : facts.mipLoadOptions;
    // OnlyFirstMip(12.5.1절 7 SC2 — UE Texture2D.cpp 776–806이 로드 때 하는 일): 2의 거듭제곱인
    // Texture2D는 쿠킹 사슬의 mip 하나(CookOnlyFirstMipIndex)만 남긴다. 2의 거듭제곱이 아니면
    // 그대로 두고 경고다(UE TextureDerivedData.cpp 2984–2996). 다른 클래스는 효과가 없다.
    Span<const TextureCookMip> kept = mips;
    if (mipLoad == TextureMipLoadOptions::OnlyFirstMip &&
        dimension == TextureDimension::Texture2D && mips.Size() > 1) {
        if (CookIsPowerOfTwo(mips[0].sizeX) && CookIsPowerOfTwo(mips[0].sizeY)) {
            const uint32 index = CookOnlyFirstMipIndex(
                mips[0].sizeX, mips[0].sizeY, static_cast<uint32>(mips.Size()),
                facts.numCinematicMipLevels, group, output.info.pixelFormat);
            kept = mips.Slice(index, 1);
        } else if (auto warned = CookWarn(context, AssetDiagnosticCode::OnlyFirstMipIgnored, 0);
                   !warned) {
            return warned;
        }
    }

    const uint32 count = static_cast<uint32>(kept.Size());
    // 12.5.1절 3번 비스트리밍 조건이다.
    const bool streaming =
        !facts.neverStream && facts.lodGroup != TextureGroup::UI && count > 1 &&
        settings.mipGenSettings != TextureMipGenSettings::NoMipmaps && !CookIsCube(dimension) &&
        CookIsPowerOfTwo(kept[0].sizeX) && CookIsPowerOfTwo(kept[0].sizeY) &&
        (dimension != TextureDimension::Volume || CookIsPowerOfTwo(kept[0].sizeZ)) &&
        mipLoad != TextureMipLoadOptions::OnlyFirstMip &&
        facts.availability != TextureAvailability::CPU;
    const uint32 resident = TextureResidentTailMips(count, streaming, output.info.pixelFormat,
                                                    kept[0].sizeX, kept[0].sizeY);
    // 선택 mip(AssetSystem 21.1 7 OP3): 위 스트리밍 mip 가운데 O개다. 선택 출력이 없으면(서버·대체)
    // 0이다(메타가 늘 읽을 수 있는 mip을 선택으로 알리지 않게).
    const uint32 streamingMips = count - resident;
    const uint32 optional =
        context.optionalSidecar == nullptr
            ? 0
            : TextureOptionalMipCount(count, streamingMips,
                                      settings.mipGenSettings == TextureMipGenSettings::NoMipmaps,
                                      group, context.profile->textureGroupOptionalQualityLevel);
    // DuplicateNonOptionalMips: 나머지 스트리밍 mip이 패키지 안이라 사본을 아무도 읽지 않는다 —
    // 만들지 않고 알린다.
    if (group.duplicateNonOptionalMips && streamingMips > optional) {
        if (auto warned = CookWarn(context, AssetDiagnosticCode::NonOptionalMipsNotDuplicated, 0);
            !warned) {
            return warned;
        }
    }

    // 9. 쿠킹 패키지 — platformData를 채우고 쓰고, 성공·실패 모두 되돌린다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    Array<uint8> tail(allocator);
    Result<void> filled = Result<void>::Success();
    {
        auto borrowed = registry.ResolveForWrite<Texture>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        filled = CookFillPlatformData(value.Value()->platformData, dimension, output, kept,
                                      resident, optional, facts.sampler, bulk, tail);
        // 스트리밍 그룹 메타(12.5.1절 7 SC3 — 그룹 값 그대로).
        TextureStreamingMeta& meta = value.Value()->platformData.streaming;
        meta.numStreamedMips = group.numStreamedMips;
        meta.highPriorityLoad = group.highPriorityLoad;
        meta.lodBias = group.lodBias;
        meta.maxLodSize = group.maxLodSize;
        meta.lodBiasSmaller = group.lodBiasSmaller;
        meta.lodBiasSmallest = group.lodBiasSmallest;
        meta.maxLodSizeSmaller = group.maxLodSizeSmaller;
        meta.maxLodSizeSmallest = group.maxLodSizeSmallest;
        meta.maxLodSizeLow = group.maxLodSizeLow;
        meta.maxLodSizeMedium = group.maxLodSizeMedium;
        meta.maxLodSizeHigh = group.maxLodSizeHigh;
        meta.maxLodSizeEpic = group.maxLodSizeEpic;
        meta.numOptionalMips = optional;
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    // bulk 정렬은 max(프로파일, 4 KiB)다(렌더 요구 — 12.14절 A5j3).
    Result<void> cooked = filled ? WriteCookedPackage(write, TextureStreamingBulkAlignment)
                                 : CookFail(context, AssetDiagnosticCode::None, filled.Error());

    Result<void> restored = CookResetPlatformData(registry, access, asset.Value());
    if (!cooked) {
        return cooked;
    }

    if (!restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    // 미적중이면 Put한다(값 byte를 옮긴다 — 쓰기가 끝난 뒤). Put 실패는 required일 때만 오류다.
    if (nuggets == nullptr || hit) {
        return Result<void>::Success();
    }

    Array<NuggetValue> values(allocator);
    if (auto reserved = values.TryReserve(built.mips.Size() + 1); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    NuggetValue head(allocator);
    head.id = NuggetSccValueId(0, 0);
    head.bytes = Move(builtHeader);
    (void)values.TryPushBack(Move(head));
    for (usize index = 0; index < built.mips.Size(); ++index) {
        NuggetValue mip(allocator);
        mip.id = NuggetSccValueId(0, static_cast<uint32>(index + 1));
        mip.bytes = Move(built.mips[index].bytes);
        (void)values.TryPushBack(Move(mip));
    }

    NuggetCachePut put;
    put.bucket = NuggetBucketTexture;
    put.key = sccKey;
    put.values = values.View();
    const AssetId members[1] = {assetId};
    const NuggetCachePutResult stored = nuggets->PutScc(Span<const AssetId>(members), put);
    if (stored.status == NuggetStatus::Conflict) {
        if (auto warned = CookWarn(context, AssetDiagnosticCode::NuggetConflict); !warned) {
            return warned;
        }
    }

    if (stored.failed && nuggets->IsRequired()) {
        return CookFail(context, AssetDiagnosticCode::None,
                        stored.error != ErrorCode::None ? stored.error : ErrorCode::IoError);
    }

    return Result<void>::Success();
}

Result<void> RegisterTextureCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<Texture>(), *static_cast<const TextureCookProcessor*>(state));
}

} // namespace rocks
