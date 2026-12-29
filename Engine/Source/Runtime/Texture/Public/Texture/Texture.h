#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetRuntime/StreamableRenderAsset.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Object/ObjectRefs.h>
#include <Texture/TextureSource.h>

// 텍스처 에셋 클래스다(Docs/Design/AssetSystem 12.1·12.4·12.8절, UE 5.8 UTexture와 차원 클래스).
// 필드 이름(도구 이름도)은 Rocks 규칙대로 camelCase이고 bool에 b 접두를 붙이지 않는다(UE 이름은
// 12.4절 대응표 — LODGroup → lodGroup, bFlipGreenChannel → flipGreenChannel). 기본값은 UE
// 생성자 값이다(Texture.cpp 148행 — 그 밖은 0). EditorOnly 구분은 UE WITH_EDITORONLY_DATA 구간과
// 같다. 계약 설정(12.4.1절)은 스키마에 있고 CheckTextureSettings(Texture/TextureSettingsCheck.h)가
// 판정한다.
namespace rocks {

// 텍스처 공통 설정이다(UE UTexture — 추상).
ROCKS_CLASS(Abstract, ScriptType)
class ROCKS_TEXTURE_API Texture : public StreamableRenderAsset {
    ROCKS_GENERATED_BODY()

public:
    explicit Texture(Allocator& allocator) noexcept
        :
#if ROCKS_WITH_EDITOR_DATA
          layerFormatSettings(allocator),
#endif
          downscale(allocator), platformData(allocator) {
    }

    // ---- 에디터 데이터(UE WITH_EDITORONLY_DATA) ----
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) TextureSource source;
    // 색 보정(12.18 TP2b — UE AdjustColorsNew·Old).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Brightness")
    float adjustBrightness = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Brightness Curve")
    float adjustBrightnessCurve = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Vibrance", Min = 0,
                   Max = 1)
    float adjustVibrance = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Saturation")
    float adjustSaturation = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "RGBCurve")
    float adjustRGBCurve = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Hue", Min = 0,
                   Max = 360)
    float adjustHue = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Min Alpha")
    float adjustMinAlpha = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", DisplayName = "Max Alpha")
    float adjustMaxAlpha = 1.0f;
    // 압축(비압축 쿠킹에서는 결과를 바꾸지 않는다).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression",
                   DisplayName = "Compress Without Alpha")
    uint32 compressionNoAlpha : 1 = 0;
    ROCKS_PROPERTY(EditorOnly) uint32 compressionForceAlpha : 1 = 0;
    ROCKS_PROPERTY(EditorOnly) uint32 compressionNone : 1 = 0;
    // Oodle 인코더 전용이라 기록만 한다(12.18 TP7 — Rocks는 Oodle을 쓰지 않는다, 12.17절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression", Advanced)
    TextureLossyCompressionAmount lossyCompressionAmount = TextureLossyCompressionAmount::Default;
    // Rocks는 Oodle을 쓰지 않는다 — 기록만(UE가 새 텍스처에 최신 버전을 쓴다).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression", Advanced, NoReset)
    Name oodleTextureSdkVersion;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression", Advanced,
                   DisplayName = "Maximum Texture Size", Min = 0)
    int32 maxTextureSize = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression", Advanced,
                   DisplayName = "ASTC Compression Quality")
    TextureCompressionQuality compressionQuality = TextureCompressionQuality::Default;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compression", Advanced, NoReset,
                   DisplayName = "Compression Cache ID")
    Guid compressionCacheId;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced)
    bool doScaleMipsForAlphaCoverage = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced, Min = 0, Max = 1,
                   EnableIf = "doScaleMipsForAlphaCoverage")
    Vec4d alphaCoverageThresholds = Vec4d{0.0, 0.0, 0.0, 0.0};
    // 기록만(빌드 결과에 영향 없음 — 12.4.1절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced,
                   DisplayName = "Use Improved Image Processing")
    bool useNewMipFilter = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Level Of Detail", Advanced)
    uint32 preserveBorder : 1 = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced)
    uint32 flipGreenChannel : 1 = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", DisplayName = "Padding and Resizing")
    TexturePowerOfTwoSetting powerOfTwoMode = TexturePowerOfTwoSetting::None;
    ROCKS_PROPERTY(
        EditorOnly, Edit, Category = "Texture",
        ShowIf = "(powerOfTwoMode == TexturePowerOfTwoSetting::PadToPowerOfTwo || powerOfTwoMode "
                 "== TexturePowerOfTwoSetting::PadToSquarePowerOfTwo) && !padWithBorderColor")
    Color paddingColor = Color{0, 0, 0, 255};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture",
                   ShowIf = "powerOfTwoMode == TexturePowerOfTwoSetting::PadToPowerOfTwo || "
                            "powerOfTwoMode == TexturePowerOfTwoSetting::PadToSquarePowerOfTwo")
    bool padWithBorderColor = false;
    ROCKS_PROPERTY(
        EditorOnly, Edit, Category = "Texture",
        ShowIf = "powerOfTwoMode == TexturePowerOfTwoSetting::ResizeToSpecificResolution")
    int32 resizeDuringBuildX = 0;
    ROCKS_PROPERTY(
        EditorOnly, Edit, Category = "Texture",
        ShowIf = "powerOfTwoMode == TexturePowerOfTwoSetting::ResizeToSpecificResolution")
    int32 resizeDuringBuildY = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments") bool chromaKeyTexture = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", Min = 0,
                   EnableIf = "chromaKeyTexture")
    float chromaKeyThreshold = 1.0f / 255.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Adjustments", EnableIf = "chromaKeyTexture")
    Color chromaKeyColor = Color{255, 0, 255, 255};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Level Of Detail")
    TextureMipGenSettings mipGenSettings = TextureMipGenSettings::FromTextureGroup;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compositing") ObjectRef<Texture> compositeTexture;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compositing", Advanced)
    TextureCompositeMode compositeTextureMode = TextureCompositeMode::NormalRoughnessToAlpha;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Compositing", Advanced)
    float compositePower = 1.0f;
    ROCKS_PROPERTY(EditorOnly)
    Array<TextureFormatSettings> layerFormatSettings;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced,
                   DisplayName = "Normalize after making mips",
                   EnableIf = "compressionSettings == TextureCompressionSettings::Normalmap")
    uint8 normalizeNormals : 1 = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced,
                   DisplayName = "sRGB Use Legacy Gamma", EnableIf = "srgb")
    uint8 useLegacyGamma : 1 = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Texture", Advanced)
    TextureSourceColorSettings sourceColorSettings;
#endif

    // ---- 저장(런타임) ----
    ROCKS_PROPERTY(Edit, Category = "Level Of Detail", DisplayName = "LOD Bias") int32 lodBias = 0;
    ROCKS_PROPERTY(Edit, Category = "Compression")
    TextureCompressionSettings compressionSettings = TextureCompressionSettings::Default;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced)
    TextureFilter filter = TextureFilter::Default;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced)
    TextureMipLoadOptions mipLoadOptions = TextureMipLoadOptions::Default;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced,
                   EnableIf = "useVirtualTextureStreamingPriority")
    VirtualTextureProducerPriority virtualTextureStreamingPriority =
        VirtualTextureProducerPriority::Normal;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, EnableIf = "virtualTextureStreaming")
    uint8 virtualTexturePrefetchMips = 0;
    ROCKS_PROPERTY(Edit, Category = "Compression", Advanced)
    TextureCookPlatformTilingSettings cookPlatformTilingSettings =
        TextureCookPlatformTilingSettings::FromTextureGroup;
    // Oodle 인코더 전용이라 기록만 한다(12.18 TP7).
    ROCKS_PROPERTY(Edit, Category = "Compression", Advanced,
                   DisplayName = "Preserve Extremes When Compressing With Oodle")
    bool oodlePreserveExtremes = false;
    ROCKS_PROPERTY(Edit, Category = "Level Of Detail", DisplayName = "Texture Group")
    TextureGroup lodGroup = TextureGroup::World;
    // 플랫폼별 축소 비율이다(UE FPerPlatformFloat Downscale — 12.18 TP3, 키는 TargetProfile id).
    ROCKS_PROPERTY(Edit, Category = "Level Of Detail", Advanced, Min = 0, Max = 8)
    PerPlatformFloat downscale;
    ROCKS_PROPERTY(Edit, Category = "Level Of Detail", Advanced)
    TextureDownscaleOptions downscaleOptions = TextureDownscaleOptions::Default;
    ROCKS_PROPERTY(Edit, Category = "Texture")
    TextureAvailability availability = TextureAvailability::GPU;
    ROCKS_PROPERTY(Edit, Category = "Texture", DisplayName = "sRGB") uint8 srgb : 1 = 1;
    ROCKS_PROPERTY() uint8 noTiling : 1 = 0;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced) uint8 virtualTextureStreaming : 1 = 0;
    ROCKS_PROPERTY(Edit, Category = "Level Of Detail", Advanced, InlineToggle)
    uint32 useVirtualTextureStreamingPriority : 1 = 0;
    // YCoCg 블록 스케일을 켠다(12.18 TP7 — UE는 RVT만 켜는 편집 불가 칸, 빌드가 4×4 블록 배율을
    // B에 쓴다).
    ROCKS_PROPERTY() uint8 compressionYCoCg : 1 = 0;
    // 쿠킹 데이터(쿠킹 처리기가 채운다 — A5j).
    ROCKS_PROPERTY() TexturePlatformData platformData;
};

// 2D 텍스처다(UE UTexture2D — 주소 X·Y, Rocks Border 색). 파생 클래스(색 커브 atlas — CurveAssets
// 4장, UE UCurveLinearColorAtlas)도 2D 텍스처로 빌드·쿠킹된다.
ROCKS_CLASS()
class ROCKS_TEXTURE_API Texture2D : public Texture {
    ROCKS_GENERATED_BODY()

public:
    using Texture::Texture;

    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "X-axis Tiling Method")
    TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "Y-axis Tiling Method")
    TextureAddress addressY = TextureAddress::Wrap;
    ROCKS_PROPERTY(
        Edit, Category = "Texture", Advanced,
        EnableIf = "addressX == TextureAddress::Border || addressY == TextureAddress::Border")
    TextureBorderColor borderColor = TextureBorderColor::TransparentBlack;

#if ROCKS_WITH_EDITOR_DATA
    // 거리장 쿠킹(Rocks 확장 — 12.18 TP8): 켜면 distanceFieldChannel을 덮임(0..1, 경계 0.5)으로
    // 읽어 부호 거리장(R16F 한 mip, texel 단위, 안쪽 음수, 둘레 distanceFieldSpread texel 여백)을
    // 쿠킹한다. 압축·mip·sRGB 설정은 쓰지 않는다(해석이 HalfFloat·NoMipmaps·선형으로 바꾼다).
    // 런타임은 platformData.distanceField 메타로 여백과 원래 크기를 안다. 최대 크기 축소는
    // 출력(원래 크기 + 2·spread)이 maxTextureSize 안이도록 절반씩 줄이므로, 원래 해상도를 지키려면
    // maxTextureSize를 원본 + 2·spread 이상(또는 0)으로 둔다. 예: 512 원본·maxTextureSize 512·
    // spread 16이면 256으로 줄어 출력 288이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Distance Field") bool distanceField = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Distance Field", Min = 1, Max = 256,
                   EnableIf = "distanceField")
    uint32 distanceFieldSpread = TextureDistanceFieldDefaultSpread;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Distance Field", EnableIf = "distanceField")
    TextureDistanceFieldChannel distanceFieldChannel = TextureDistanceFieldChannel::Alpha;
#endif
};

// Cube 텍스처다(UE UTextureCube — 고유 설정 없음, 샘플러는 Clamp).
ROCKS_CLASS()
class ROCKS_TEXTURE_API TextureCube final : public Texture {
    ROCKS_GENERATED_BODY()

public:
    using Texture::Texture;
};

// 2D 배열 텍스처다(UE UTexture2DArray — 주소 X·Y·Z, 원본 Texture2D 목록).
ROCKS_CLASS()
class ROCKS_TEXTURE_API Texture2DArray final : public Texture {
    ROCKS_GENERATED_BODY()

public:
    explicit Texture2DArray(Allocator& allocator) noexcept
        : Texture(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          sourceTextures(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(Edit, Category = "Source 2D") TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Source 2D") TextureAddress addressY = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Source 2D") TextureAddress addressZ = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Source 2D",
                   EnableIf = "addressX == TextureAddress::Border || addressY == "
                              "TextureAddress::Border || addressZ == TextureAddress::Border")
    TextureBorderColor borderColor = TextureBorderColor::TransparentBlack;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Source 2D")
    ObjectRefArray<Texture2D> sourceTextures;
#endif
};

// Cube 배열 텍스처다(UE UTextureCubeArray — 원본 TextureCube 목록).
ROCKS_CLASS()
class ROCKS_TEXTURE_API TextureCubeArray final : public Texture {
    ROCKS_GENERATED_BODY()

public:
    explicit TextureCubeArray(Allocator& allocator) noexcept
        : Texture(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          sourceTextures(allocator)
#endif
    {
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Source Cube")
    ObjectRefArray<TextureCube> sourceTextures;
#endif
};

// 볼륨 텍스처다(UE UVolumeTexture — 세 축 공통 주소, 원본 2D 텍스처와 타일 크기).
ROCKS_CLASS()
class ROCKS_TEXTURE_API VolumeTexture final : public Texture {
    ROCKS_GENERATED_BODY()

public:
    using Texture::Texture;

    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced, DisplayName = "Tiling Method")
    TextureAddress addressMode = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Texture", Advanced,
                   EnableIf = "addressMode == TextureAddress::Border")
    TextureBorderColor borderColor = TextureBorderColor::TransparentBlack;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Source 2D", DisplayName = "Source Texture")
    ObjectRef<Texture2D> source2DTexture;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Source 2D", DisplayName = "Tile Size X")
    int32 source2DTileSizeX = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Source 2D", DisplayName = "Tile Size Y")
    int32 source2DTileSizeY = 0;
#endif
};

// Texture 모듈 리플렉션 타입을 등록한다(생성 집계 함수 generated::Texture::RegisterModuleTypes —
// 의존 모듈 타입도 함께). 도구·시험은 직접, 엔진은 모듈 시작이 부른다.
ROCKS_TEXTURE_API Result<void> RegisterTextureTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
