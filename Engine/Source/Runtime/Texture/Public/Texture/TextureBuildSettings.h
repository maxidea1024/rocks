#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <Texture/TextureEnums.h>

// 텍스처 빌드의 유효 설정이다(Docs/Design/AssetSystem 12.13·12.14절 — 텍스처 값 + LOD 그룹 값을
// 합친 결과, TextureTools ResolveTextureBuildSettings가 만든다). 리플렉션 struct인 까닭은 쿠킹
// 너겟 키가 이것을 WriteReflected로 쓰기 때문이다(9.1절 결정 2 — 칸을 더하면 키가 저절로 바뀐다).
// 에셋 명령 세션이 이미 등록하는 Texture 모듈에 둔다(임포트 옵션과 같은 이유).
namespace rocks {

ROCKS_STRUCT()
struct TextureBuildSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() TextureDimension dimension = TextureDimension::Texture2D;
    ROCKS_PROPERTY() TextureSourceFormat format = TextureSourceFormat::Invalid;
    ROCKS_PROPERTY() uint32 sizeX = 0;
    ROCKS_PROPERTY() uint32 sizeY = 0;
    ROCKS_PROPERTY() uint32 numSlices = 0;
    // 원본 mip 수다(12.18 TP5a — 원본 byte는 TextureSourceBytes 배치, LeaveExistingMips만 mip 1
    // 이상을 쓴다).
    ROCKS_PROPERTY() uint32 sourceMips = 1;
    // 위도·경도(equirect) 원본인지다(Renderer 28.10절 RS5h1 — UE bLongLatSource): TextureCube이고
    // 원본 slice가 1이면 해석이 켠다. 빌드 첫 단계가 원본 mip 0을 면 6개(한 변 UE
    // ComputeLongLatCubemapExtents)로 바꾼 뒤 나머지 단계를 그 6면 Cube로 돈다.
    ROCKS_PROPERTY() bool longLatCubemap = false;
    ROCKS_PROPERTY()
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    ROCKS_PROPERTY() bool srgb = true;
    ROCKS_PROPERTY() bool useLegacyGamma = false;
    ROCKS_PROPERTY()
    TextureSourceEncoding encodingOverride = TextureSourceEncoding::None;
    ROCKS_PROPERTY() bool flipGreenChannel = false;
    ROCKS_PROPERTY()
    TexturePowerOfTwoSetting powerOfTwoMode = TexturePowerOfTwoSetting::None;
    ROCKS_PROPERTY() Color paddingColor { 0, 0, 0, 255 };
    ROCKS_PROPERTY() bool padWithBorderColor = false;
    ROCKS_PROPERTY() uint32 resizeX = 0;
    ROCKS_PROPERTY() uint32 resizeY = 0;
    // SimpleAverage·NoMipmaps·Unfiltered·Sharpen0–10·Blur1–5·LeaveExistingMips·Angular(TextureCube만)
    // 하나다(FromTextureGroup은 그룹 값으로, Cube가 아닌 Angular는 SimpleAverage로 바뀐 뒤 — 12.18
    // TP1·TP5a·TP6).
    ROCKS_PROPERTY()
    TextureMipGenSettings mipGenSettings = TextureMipGenSettings::SimpleAverage;
    ROCKS_PROPERTY() bool preserveBorder = false;
    // 새 이미지 처리 경로인지다(UE bUseNewMipFilter — 주소 방식·최대 크기·커널 mip이 갈린다, 12.18
    // TP-D1).
    ROCKS_PROPERTY() bool useNewMipFilter = false;
    // alpha coverage 보존이다(텍스처 칸이 켜지고 임계값이 0이 아닐 때만 참 — 아니면 거짓·임계값 0,
    // UE GetTextureBuildSettings).
    ROCKS_PROPERTY() bool alphaCoverage = false;
    ROCKS_PROPERTY() Vec4 alphaCoverageThresholds { 0.0f, 0.0f, 0.0f, 0.0f };
    // 색 보정·chroma key다(텍스처 값 그대로 — 12.18 TP2b, UE ColorAdjustment·bChromaKeyTexture·
    // ChromaKeyColor·ChromaKeyThreshold). 너겟 키 사본은 효과가 없는 값을 기본값으로 둔다
    // (TextureCook — 보정이 필요 없으면 Adjust* 여덟 칸, chroma key가 꺼져 있으면 키 색·임계값).
    ROCKS_PROPERTY() float adjustBrightness = 1.0f;
    ROCKS_PROPERTY() float adjustBrightnessCurve = 1.0f;
    ROCKS_PROPERTY() float adjustVibrance = 0.0f;
    ROCKS_PROPERTY() float adjustSaturation = 1.0f;
    ROCKS_PROPERTY() float adjustRGBCurve = 1.0f;
    ROCKS_PROPERTY() float adjustHue = 0.0f;
    ROCKS_PROPERTY() float adjustMinAlpha = 0.0f;
    ROCKS_PROPERTY() float adjustMaxAlpha = 1.0f;
    ROCKS_PROPERTY() bool chromaKey = false;
    ROCKS_PROPERTY() float chromaKeyThreshold = 1.0f / 255.0f;
    ROCKS_PROPERTY() Color chromaKeyColor { 255, 0, 255, 255 };
    // 축소다(12.18 TP3 — UE GetDownscaleOptions 해석과 적용 조건(NoMipmaps·Texture2D) 뒤 값, 1
    // 이하면 없음). ignoredDownscale은 조건이 거짓이라 버린 값이다(0이면 없음 — DownscaleIgnored
    // 경고 입력, 너겟 키 사본은 0으로 둔다).
    ROCKS_PROPERTY() float downscale = 1.0f;
    ROCKS_PROPERTY()
    TextureDownscaleOptions downscaleOptions = TextureDownscaleOptions::Default;
    ROCKS_PROPERTY() float ignoredDownscale = 0.0f;
    // 합성(12.18 TP4 — UE CompositeTextureMode·CompositePower): 참조 텍스처가 없거나 원본이 없거나
    // CPU Availability면 Disabled다. 합성 원본 기술(형식·크기·slice·감마 — 참조 텍스처의 원본과
    // SRGB· LegacyGamma)은 쿠킹 처리기가 참조 패키지를 연 뒤 채운다(BuildTexture가 그 byte 수를
    // 본다).
    ROCKS_PROPERTY()
    TextureCompositeMode compositeMode = TextureCompositeMode::Disabled;
    ROCKS_PROPERTY() float compositePower = 1.0f;
    ROCKS_PROPERTY() TextureSourceFormat compositeFormat = TextureSourceFormat::Invalid;
    ROCKS_PROPERTY() uint32 compositeSizeX = 0;
    ROCKS_PROPERTY() uint32 compositeSizeY = 0;
    ROCKS_PROPERTY() uint32 compositeSlices = 0;
    ROCKS_PROPERTY() bool compositeSrgb = false;
    ROCKS_PROPERTY() bool compositeLegacyGamma = false;
    // Normalmap일 때만 켠다(UE bNormalizeNormals && IsNormalMap()).
    ROCKS_PROPERTY() bool normalizeNormals = false;
    // 축별 주소다(Cube·CubeArray는 Clamp — PreserveBorder Wrap 경고만 본다, 재표본은 늘 clamp).
    ROCKS_PROPERTY() TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY() TextureAddress addressY = TextureAddress::Wrap;
    ROCKS_PROPERTY() TextureAddress addressZ = TextureAddress::Wrap;
    // 쿠킹 편향(텍스처 + 그룹 LODBias)·최대 크기(0 = 없음)·그룹 크기 규칙이다(12.5절 4·7번).
    ROCKS_PROPERTY() int32 lodBias = 0;
    ROCKS_PROPERTY() int32 maxTextureSize = 0;
    ROCKS_PROPERTY() int32 minLodSize = 1;
    ROCKS_PROPERTY() int32 maxLodSize = 4096;
    // 대상이 R16 Unorm을 표본할 수 있는지다(false면 R16F — 12.14절).
    ROCKS_PROPERTY() bool norm16Supported = true;
    // 출력 형식 선택 입력이다(AssetSystem 12.17.5 3 — TextureTools SelectTextureFormat). 텍스처의
    // 압축 플래그와 LOD 그룹, 쿠킹 샘플러 필터가 Point인지, 쿠킹 대상 플랫폼(GraphicsPlatform 값)과
    // backend 비트 집합(1 << Backend — 0이면 샘플링 보장 검증을 끈다)이다.
    ROCKS_PROPERTY() bool compressionNone = false;
    ROCKS_PROPERTY() bool compressionNoAlpha = false;
    ROCKS_PROPERTY() bool compressionForceAlpha = false;
    ROCKS_PROPERTY() TextureGroup lodGroup = TextureGroup::World;
    ROCKS_PROPERTY() bool samplerPointFilter = false;
    ROCKS_PROPERTY() uint8 cookPlatform = 0;
    ROCKS_PROPERTY() uint32 cookBackends = 0;
    // ASTC 블록 크기를 정하는 압축 품질이다(12.16.2·12.17.8 7 — Android만 본다).
    ROCKS_PROPERTY()
    TextureCompressionQuality compressionQuality = TextureCompressionQuality::Default;
    // YCoCg 블록 스케일(UE bApplyYCoCgBlockScale — 텍스처 compressionYCoCg, 12.18 TP7): 4×4
    // 블록마다 R·G를 128/255 둘레로 늘리고 배율을 B에 쓴다.
    ROCKS_PROPERTY() bool applyYCoCgBlockScale = false;
    // 거리장(Rocks 확장 — 12.18 TP8): 0이 아니면 처리한 상위 mip의 distanceFieldChannel을 덮임으로
    // 읽어 둘레 이만큼 texel을 넓힌 부호 거리장 한 mip을 낸다. 해석은 Texture2D distanceField일
    // 때만 쓰고 압축 HalfFloat·NoMipmaps·srgb false를 같이 쓴다(빌드가 그 조합을 검사한다).
    ROCKS_PROPERTY() uint32 distanceFieldSpread = 0;
    ROCKS_PROPERTY()
    TextureDistanceFieldChannel distanceFieldChannel = TextureDistanceFieldChannel::Alpha;
};

} // namespace rocks
