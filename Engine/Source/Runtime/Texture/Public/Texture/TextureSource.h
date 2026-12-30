#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Texture/TextureEnums.h>

// 텍스처 값 struct다(Docs/Design/AssetSystem 12.1·12.4·12.8절): 원본(TextureSource — 에디터
// 데이터), 쿠킹 데이터(TexturePlatformData와 mip·샘플러), 설정 묶음(원본 색 설정·층 형식
// 설정·축소). 필드 이름은 camelCase다(UE 이름은 AssetSystem 12.4절 대응표).
namespace rocks {

// TextureSourceFormat 한 texel의 byte 수다(Invalid는 0 — G8 1, GA8·G16·R16F 2, GA16·RGBA8·R32F 4,
// RGBA16·RGBA16F 8, RGBA32F 16). 원본 디코더·빌드·검사가 같이 쓴다.
ROCKS_TEXTURE_API uint32 TextureSourceTexelBytes(TextureSourceFormat format) noexcept;

// 원본 mip 사슬 앞 mips개의 byte 수다(AssetSystem 12.18 TP5a — bulk는 mip 0부터 차례로 잇고, mip
// m의 크기는 max(1, n >> m), Volume이면 깊이(slices)도 줄고 그 밖 slice 수는 그대로다 — UE
// FTextureSource CalcMipOffset). mips 0이거나 uint64를 넘치면 0이다.
ROCKS_TEXTURE_API uint64 TextureSourceBytes(TextureSourceFormat format, uint32 sizeX, uint32 sizeY,
                                            uint32 slices, uint32 mips, bool volume) noexcept;

// 원본 픽셀이다(UE FTextureSource 대응 — 12.4.4절). 원본 파일 byte가 아니라 디코딩한 정규 픽셀을
// Bulk(Zstd, raw SHA-256 = 원본 정체성)로 담는다. Texture가 EditorOnly 필드로 가진다. NumMips는
// 원본 mip 사슬이다(12.18 TP5a — bulk 배치는 TextureSourceBytes), NumLayers는 1만 구현이다(다른
// 값은 계약 — CheckTextureSettings). 검증 hook은 Format이 Invalid가 아니면 크기 > 0·NumSlices ≥ 1·
// 1 ≤ NumMips ≤ 전체 사슬 길이(긴 축 — Volume 깊이 포함)를 본다(차원별 slice 규칙과 bulk byte 수는
// 빌드 판정 — A5i).
ROCKS_STRUCT()
struct TextureSource {
    ROCKS_GENERATED_BODY()

    // 형식·크기 규칙을 본다(위 설명 — 아니면 InvalidArgument).
    ROCKS_TEXTURE_API static Result<void> Validate(const TextureSource& source) noexcept;

    ROCKS_PROPERTY() TextureSourceFormat format = TextureSourceFormat::Invalid;
    ROCKS_PROPERTY() uint32 sizeX = 0;
    ROCKS_PROPERTY() uint32 sizeY = 0;
    ROCKS_PROPERTY() uint32 numSlices = 0;
    ROCKS_PROPERTY() uint32 numMips = 1;
    ROCKS_PROPERTY() uint32 numLayers = 1;
    ROCKS_PROPERTY() BulkDataRef bulk;
};

// 원본 색 해석 설정이다(UE FTextureSourceColorSettings — 12.2절). 색도 좌표 기본은 (0, 0)이다(UE
// 생성자 — ColorSpace에 따라 UE는 UpdateColorSpaceChromaticities가 채운다, Texture.cpp 262–270).
// 구현은 EncodingOverride None·Linear·sRGB와 ColorSpace None·sRGB이고 나머지는 계약이다.
ROCKS_STRUCT()
struct TextureSourceColorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Color Management")
    TextureSourceEncoding encodingOverride = TextureSourceEncoding::None;
    ROCKS_PROPERTY(Edit, Category = "Color Management")
    TextureColorSpace colorSpace = TextureColorSpace::None;
    ROCKS_PROPERTY(Edit, Category = "Color Management",
                   ShowIf = "colorSpace == TextureColorSpace::Custom")
    Vec2d redChromaticityCoordinate = Vec2d{0.0, 0.0};
    ROCKS_PROPERTY(Edit, Category = "Color Management",
                   ShowIf = "colorSpace == TextureColorSpace::Custom")
    Vec2d greenChromaticityCoordinate = Vec2d{0.0, 0.0};
    ROCKS_PROPERTY(Edit, Category = "Color Management",
                   ShowIf = "colorSpace == TextureColorSpace::Custom")
    Vec2d blueChromaticityCoordinate = Vec2d{0.0, 0.0};
    ROCKS_PROPERTY(Edit, Category = "Color Management",
                   ShowIf = "colorSpace == TextureColorSpace::Custom")
    Vec2d whiteChromaticityCoordinate = Vec2d{0.0, 0.0};
    ROCKS_PROPERTY(
        Edit, Category = "Color Management",
        EnableIf = "colorSpace != TextureColorSpace::None && colorSpace != TextureColorSpace::sRGB")
    TextureChromaticAdaptationMethod chromaticAdaptationMethod =
        TextureChromaticAdaptationMethod::Bradford;
};

// 층별 형식 설정이다(UE FTextureFormatSettings — 다층 원본, 계약).
ROCKS_STRUCT()
struct TextureFormatSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY()
    TextureCompressionSettings compressionSettings = TextureCompressionSettings::Default;
    ROCKS_PROPERTY() uint8 compressionNoAlpha : 1 = 0;
    ROCKS_PROPERTY() uint8 compressionForceAlpha : 1 = 0;
    ROCKS_PROPERTY() uint8 compressionNone : 1 = 0;
    ROCKS_PROPERTY() uint8 compressionYCoCg : 1 = 0;
    ROCKS_PROPERTY() uint8 srgb : 1 = 0;
};

// 쿠킹 mip 하나다(12.1절): 크기, 패딩 제외 byte 수, 위치(스트리밍 mip은 Bulk, 상주 꼬리 mip은
// TexturePlatformData::TailBulk 안 오프셋 — 한 mip의 모든 slice·면·깊이를 함께 담는다).
ROCKS_STRUCT()
struct TextureMipData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 sizeX = 0;
    ROCKS_PROPERTY() uint32 sizeY = 0;
    ROCKS_PROPERTY() uint32 sizeZ = 0;
    ROCKS_PROPERTY() uint64 byteSize = 0;
    ROCKS_PROPERTY() BulkDataRef bulk;
    ROCKS_PROPERTY() uint64 tailOffset = 0;
};

// 쿠킹 샘플러다(텍스처·LOD 그룹에서 정한 값 — 렌더러가 그대로 쓴다).
ROCKS_STRUCT()
struct TextureSamplerSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() TextureSamplerFilter filter = TextureSamplerFilter::Bilinear;
    ROCKS_PROPERTY() uint32 maxAniso = 0;
    ROCKS_PROPERTY() TextureAddress addressU = TextureAddress::Wrap;
    ROCKS_PROPERTY() TextureAddress addressV = TextureAddress::Wrap;
    ROCKS_PROPERTY() TextureAddress addressW = TextureAddress::Wrap;
    ROCKS_PROPERTY()
    TextureBorderColor borderColor = TextureBorderColor::TransparentBlack;
};

// 런타임 스트리밍이 TargetProfile 없이 상주 범위를 정하는 LOD 그룹 값이다(AssetSystem 12.5.1절 7
// SC3 — 쿠킹이 그룹에서 복사한다, UE FTextureLODGroup 같은 이름 칸). 해석은 런타임 몫이다(UE
// SetupGroup: 에디터가 아니면 메모리 등급 값이 0보다 클 때 LODBias·MaxLODSize를 바꾸고, 품질 등급
// 상한을 쓴다 — TextureLODSettings.cpp 55–104). 쿠킹 편향·최대 크기는 이미 mip에 반영되어 있다
// (lodBias·maxLodSize는 쿠킹이 쓴 그룹 값 — 등급 값과의 차이를 런타임이 잴 때 쓴다).
ROCKS_STRUCT()
struct TextureStreamingMeta {
    ROCKS_GENERATED_BODY()

    // 스트리밍할 수 있는 mip 수(−1 = 전부)와 높은 로드 우선순위다.
    ROCKS_PROPERTY() int32 numStreamedMips = -1;
    ROCKS_PROPERTY() bool highPriorityLoad = false;
    // 쿠킹이 쓴 그룹 LODBias·MaxLODSize다.
    ROCKS_PROPERTY() int32 lodBias = 0;
    ROCKS_PROPERTY() int32 maxLodSize = 0;
    // 장치 메모리 등급 Smaller·Smallest 값이다(0 이하 = 없음 — UE 기본 −1).
    ROCKS_PROPERTY() int32 lodBiasSmaller = -1;
    ROCKS_PROPERTY() int32 lodBiasSmallest = -1;
    ROCKS_PROPERTY() int32 maxLodSizeSmaller = -1;
    ROCKS_PROPERTY() int32 maxLodSizeSmallest = -1;
    // 품질 등급 Low·Medium·High·Epic 상한이다. 그룹에 하나도 없으면 넷 다 −1이고, 하나라도 있으면
    // 쿠킹이 빈 등급을 채우고 낮은 등급이 높은 등급보다 크지 않게 맞춘 값이다(TextureTools
    // TextureQualityMaxSizes).
    ROCKS_PROPERTY() int32 maxLodSizeLow = -1;
    ROCKS_PROPERTY() int32 maxLodSizeMedium = -1;
    ROCKS_PROPERTY() int32 maxLodSizeHigh = -1;
    ROCKS_PROPERTY() int32 maxLodSizeEpic = -1;
    // 선택 payload(선택 sidecar)에 둔 위 mip 수다(AssetSystem 21.1 7 — mip [0, 이 값)는 Package의
    // 선택 payload 가용 상태가 Available일 때만 읽을 수 있다, UE NumNonOptionalMips의 나머지).
    ROCKS_PROPERTY() uint32 numOptionalMips = 0;
};

// 거리장 텍스처의 메타다(Rocks 확장 — AssetSystem 12.18 TP8). spread가 0이면 거리장이 아니다.
// 거리장이면 플랫폼 데이터는 R16F 한 mip이고 크기는 (contentSizeX + 2·spread)×(contentSizeY +
// 2·spread)다. 값은 texel 단위 부호 거리(안쪽 음수)이고, 원래 그림은 둘레 spread texel을 뺀 안쪽
// contentSizeX×contentSizeY다. 예: UI 유리 모양은 안쪽 uv를 모양 rect에 잇고 여백까지 표본한다.
ROCKS_STRUCT()
struct TextureDistanceFieldMeta {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 spread = 0;
    ROCKS_PROPERTY() uint32 contentSizeX = 0;
    ROCKS_PROPERTY() uint32 contentSizeY = 0;
};

// 쿠킹 데이터다(UE FTexturePlatformData 대응 — 12.1절). 쿠킹 처리기(A5j)가 채우고 에디터
// 패키지에서는 기본값이라 차이 저장이 생략한다. PixelFormat은 GraphicsTypes PixelFormat 번호다(저장
// 형식 — 번호를 바꾸지 않는다, 12.8절). 검증 hook은 PixelFormat이 0(아직 없음)이거나 알려진 비압축
// 색 형식인지 본다. mip 크기 사슬·꼬리 범위의 일관성은 쿠킹 처리기와 렌더 업로드가 본다.
ROCKS_STRUCT()
struct TexturePlatformData {
    ROCKS_GENERATED_BODY()

    explicit TexturePlatformData(Allocator& allocator) noexcept : mips(allocator) {
    }

    // PixelFormat 번호를 본다(위 설명 — 아니면 InvalidArgument).
    ROCKS_TEXTURE_API static Result<void> Validate(const TexturePlatformData& data) noexcept;

    ROCKS_PROPERTY() TextureDimension dimension = TextureDimension::Texture2D;
    ROCKS_PROPERTY() uint8 pixelFormat = 0;
    ROCKS_PROPERTY() bool srgb = false;
    ROCKS_PROPERTY() TextureSwizzle swizzleR = TextureSwizzle::R;
    ROCKS_PROPERTY() TextureSwizzle swizzleG = TextureSwizzle::G;
    ROCKS_PROPERTY() TextureSwizzle swizzleB = TextureSwizzle::B;
    ROCKS_PROPERTY() TextureSwizzle swizzleA = TextureSwizzle::A;
    ROCKS_PROPERTY() uint32 sizeX = 0;
    ROCKS_PROPERTY() uint32 sizeY = 0;
    ROCKS_PROPERTY() uint32 sizeZ = 0;
    ROCKS_PROPERTY() uint32 numMips = 0;
    ROCKS_PROPERTY() uint32 numSlices = 0;
    ROCKS_PROPERTY() Array<TextureMipData> mips;
    ROCKS_PROPERTY() BulkDataRef tailBulk;
    ROCKS_PROPERTY() uint32 residentTailMips = 0;
    ROCKS_PROPERTY() TextureSamplerSettings sampler;
    ROCKS_PROPERTY() TextureStreamingMeta streaming;
    // 거리장 메타다(12.18 TP8 — 거리장이 아니면 모두 0).
    ROCKS_PROPERTY() TextureDistanceFieldMeta distanceField;
};

} // namespace rocks
