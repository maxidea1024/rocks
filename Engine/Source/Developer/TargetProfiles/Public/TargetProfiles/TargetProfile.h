#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextDiagnostics.h>
#include <TargetProfiles/MeshLodGroup.h>
#include <Texture/TextureEnums.h>

// 대상 프로파일이다(Docs/Design/AssetSystem 10.2절 결정 2·10.3절 1항·10.3.1절 A4f1). 엔진
// `Engine/Config/TargetProfiles/<id>.json5` 위에 프로젝트 `Config/TargetProfiles/<id>.json5`를
// ReflectionText ImportJson으로 덮는다(struct 재귀 멤버 병합·배열과 Map 통째 교체 — 텍스처와 메시의
// LOD 그룹 테이블만 키별 병합 `TextMapMergeByKey`). 쿠커(AssetCooker)·셰이더
// 도구(`shader-compile`)·Development 실행 파일의 셰이더 공급자가 같은 함수로 읽는다(출처는 하나 —
// AssetCooker·에셋 DB를 링크하지 않는다).
//
// 사용 예:
//   TargetProfileContext context{&allocator, &files, &registry, access, &types, engineConfig,
//   config}; TargetProfile profile(allocator); TextDiagnostics diagnostics(allocator);
//   TargetProfileFailure failure;
//   if (auto read = ReadTargetProfile(context, "Windows", profile, diagnostics, &failure); !read) {
//       /* failure.file·field·index, diagnostics의 위치 */
//   }
namespace rocks {

class TypeRegistry;

// 쿠킹 bulk 압축이다(10절 — entry 단위, 기본 None).
ROCKS_ENUM()
enum class CookBulkCodec : uint8 {
    None = 0,
    Zstd = 1
};

// LOD 그룹의 min·mag 필터다(UE FTextureLODGroup MinMagFilter — FName point·linear·aniso,
// Docs/Design/AssetSystem 12.14절).
ROCKS_ENUM()
enum class TextureLodMinMagFilter : uint8 {
    Point = 0,
    Linear = 1,
    Aniso = 2
};

// LOD 그룹의 mip 필터다(UE MipFilter — point·linear).
ROCKS_ENUM()
enum class TextureLodMipFilter : uint8 {
    Point = 0,
    Linear = 1
};

// 텍스처 LOD 그룹 하나다(UE FTextureLODGroup — 12.4.5·12.14절, 기본값은 UE 멤버 기본값
// TextureLODSettings.h). 표에 없는 그룹은 이 기본값이다.
ROCKS_STRUCT()
struct TextureLodGroup {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 minLodSize = 1;
    ROCKS_PROPERTY() int32 maxLodSize = 4096;
    ROCKS_PROPERTY() int32 lodBias = 0;
    ROCKS_PROPERTY()
    TextureMipGenSettings mipGenSettings = TextureMipGenSettings::SimpleAverage;
    // 0이면 전역 값이다.
    ROCKS_PROPERTY() int32 maxAniso = 0;
    ROCKS_PROPERTY() bool highPriorityLoad = false;
    ROCKS_PROPERTY()
    TextureMipLoadOptions mipLoadOptions = TextureMipLoadOptions::AllMips;
    ROCKS_PROPERTY() bool cookPlatformTilingDisabled = false;
    ROCKS_PROPERTY()
    TextureLodMinMagFilter minMagFilter = TextureLodMinMagFilter::Aniso;
    ROCKS_PROPERTY() TextureLodMipFilter mipFilter = TextureLodMipFilter::Point;
    // 축소 비율·필터다(UE FTextureLODGroup Downscale·DownscaleOptions — 그룹 값은 [1, 8]로 잘라
    // 쓴다, AssetSystem 12.18 TP3).
    ROCKS_PROPERTY() float downscale = 1.0f;
    ROCKS_PROPERTY()
    TextureDownscaleOptions downscaleOptions = TextureDownscaleOptions::Default;
    // 런타임 스트리밍 칸(쿠킹이 플랫폼 데이터 스트리밍 메타로 옮긴다 — AssetSystem 12.5.1절 7 SC3):
    // 스트리밍 mip 수(-1 = 전부), 장치 메모리 등급 Smaller·Smallest 값(0 이하 = 없음 — UE 기본 -1),
    // UE 5.8 품질 등급별 상한(-1 = 없음, 다른 음수는 프로필 검증이 거부 — 프로필
    // textureGroupOptionalQualityLevel이 0–3이면 선택 mip 수에도 쓴다, AssetSystem 21.1 7).
    ROCKS_PROPERTY() int32 numStreamedMips = -1;
    ROCKS_PROPERTY() int32 lodBiasSmaller = -1;
    ROCKS_PROPERTY() int32 lodBiasSmallest = -1;
    ROCKS_PROPERTY() int32 maxLodSizeSmaller = -1;
    ROCKS_PROPERTY() int32 maxLodSizeSmallest = -1;
    ROCKS_PROPERTY() int32 maxLodSizeLow = -1;
    ROCKS_PROPERTY() int32 maxLodSizeMedium = -1;
    ROCKS_PROPERTY() int32 maxLodSizeHigh = -1;
    ROCKS_PROPERTY() int32 maxLodSizeEpic = -1;
    // 선택 mip 패키지 칸(UE FTextureLODGroup OptionalLODBias·OptionalMaxLODSize·
    // DuplicateNonOptionalMips 기본값 — AssetSystem 21.1 7): 쿠킹 상위 mip 가운데 선택 payload에 둘
    // mip을 정한다. 음수는 프로필 검증이 거부한다. duplicateNonOptionalMips는 저장만 하고, 켜져
    // 있고 선택 mip 아래 남는 스트리밍 mip이 있으면 쿠킹 경고다(사본은 스트리밍 mip이 sidecar로
    // 옮길 때까지 만들지 않는다).
    ROCKS_PROPERTY() int32 optionalLodBias = 0;
    ROCKS_PROPERTY() int32 optionalMaxLodSize = 4096;
    ROCKS_PROPERTY() bool duplicateNonOptionalMips = false;
};

// backend 하나의 셰이더 형식 목록이다(선호 순서 — 10.3절 1항). 리플렉션 Map 값은 컨테이너를 담지
// 못해 struct 하나로 감싼다(JSON `{"D3D12": {"formats": ["D3D12_SM6"]}}` — 10.3.1절).
ROCKS_STRUCT()
struct ShaderFormatList {
    ROCKS_GENERATED_BODY()

    explicit ShaderFormatList(Allocator& allocator) noexcept : formats(allocator) {
    }

    ROCKS_PROPERTY() Array<String> formats;
};

// 오디오 쿠킹 rate 칸이 받는 범위다(0은 재정의 없음 — Docs/Design/AudioSystem 3.39.1절). Audio
// 모듈의 MinPlatformSampleRate·MaxPlatformSampleRate와 같다(AudioTools가 static_assert로 맞춘다 —
// TargetProfiles는 Audio를 링크하지 않는다).
inline constexpr uint32 AudioCookMinSampleRate = 8000;
inline constexpr uint32 AudioCookMaxSampleRate = 192000;

// 플랫폼 오디오 쿠킹 재정의다(Docs/Design/AudioSystem 3.39.1절, UE FPlatformAudioCookOverrides —
// 기본값은 UE 멤버 기본값·BaseEngine.ini 플랫폼 절). rate는 0(재정의 없음)이거나
// [AudioCookMinSampleRate, AudioCookMaxSampleRate]이고, 배수는 유한하고 0 이상이다.
ROCKS_STRUCT()
struct AudioCookOverrides {
    ROCKS_GENERATED_BODY()

    // 켜면 PCM16·ADPCM을 SoundClip sampleRateQuality의 rate로 낮춰 쿠킹한다(UE bResampleForDevice —
    // Opus는 늘 48 kHz).
    ROCKS_PROPERTY() bool resampleForDevice = false;
    // sampleRateQuality(Max·High·Medium·Low·Min)별 rate 상한이다(UE PlatformSampleRates).
    ROCKS_PROPERTY() uint32 maxSampleRate = 48000;
    ROCKS_PROPERTY() uint32 highSampleRate = 32000;
    ROCKS_PROPERTY() uint32 mediumSampleRate = 24000;
    ROCKS_PROPERTY() uint32 lowSampleRate = 12000;
    ROCKS_PROPERTY() uint32 minSampleRate = 8000;
    // 모든 압축 품질에 곱한다(UE CompressionQualityModifier — floor 뒤 [1, 100]으로 자른다).
    ROCKS_PROPERTY() float compressionQualityModifier = 1.0f;
};

// AudioCookOverrides 칸 번호다(TargetProfileField::AudioCook의 index — 검증·명령 메시지가 같이
// 쓴다).
enum class AudioCookFieldIndex : uint32 {
    ResampleForDevice = 0,
    MaxSampleRate = 1,
    HighSampleRate = 2,
    MediumSampleRate = 3,
    LowSampleRate = 4,
    MinSampleRate = 5,
    CompressionQualityModifier = 6,
    Count = 7
};

// 프로젝트 셰이더 설정이다(Docs/Design/Renderer 32.4절 RS9a2 — UE 셰이더 컴파일 환경을 바꾸는
// read-only 프로젝트 설정 대응, 기본값은 UE 기본). 값을 바꾸면 그 설정을 읽는 머티리얼이 다시
// 번역·컴파일되고(번역 대상 칸 — 번역 키), 쿠킹 매니페스트가 값을 실어 렌더러가 같은 값의 엔진
// 셰이더 퍼뮤테이션을 고른다.
//
// 사용 예(프로젝트 `Config/TargetProfiles/Windows.json5`):
//   {"shaderSettings": {"clearCoatBottomNormal": true, "irisNormal": true,
//                       "forwardScreenSpaceReflections": true}}
ROCKS_STRUCT()
struct ShaderSettings {
    ROCKS_GENERATED_BODY()

    // ClearCoat 아래 법선이다(UE r.ClearCoatNormal → CLEAR_COAT_BOTTOM_NORMAL). 켜면 ClearCoat
    // 머티리얼의 ClearCoatBottomNormal 출력이 바닥층 조명 법선이 된다(GBuffer D z·a에 위 법선과의
    // oct 차).
    ROCKS_PROPERTY() bool clearCoatBottomNormal = false;
    // Eye 홍채 법선이다(UE r.IrisNormal → IRIS_NORMAL, Renderer 32.10.4절 RS9b5b). 켜면 Eye
    // 머티리얼의 ClearCoatBottomNormal 출력이 홍채 법선, TangentOutput이 caustic 평면 법선이 된다
    // (GBuffer B r·g와 D g·b에 픽셀 법선과의 oct 차, 조명 specular 0.25).
    ROCKS_PROPERTY() bool irisNormal = false;
    // Forward+ screen-space 반사다(UE r.Mobile.ScreenSpaceReflections → MOBILE_SSR_ENABLED,
    // Renderer 34.2절 RS10d). 켜면 Forward+ 불투명·masked base pass가 이전 프레임 장면 색에 거울
    // 근처 ray 하나를 HZB로 추적해 반사 IBL 위에 합성한다(fully rough·Unlit 제외).
    ROCKS_PROPERTY() bool forwardScreenSpaceReflections = false;
    // 다층 표면 화소 데이터의 화소당 byte 예산이다(UE r.Substrate.BytesPerPixel, LayeredSurface
    // 8.4절). LayeredMinBytesPerPixel–LayeredMaxBytesPerPixel이고 4의 배수로 올린다. 예산을 넘는
    // 머티리얼은 깊은 층부터 접힌다. CookSettings renderPaths에 DeferredLayered가 있을 때만 쓴다.
    ROCKS_PROPERTY() uint32 layeredBytesPerPixel = 80;
    // 화소당 closure 수 예산이다(UE r.Substrate.ProjectClosuresPerPixel).
    // 1–LayeredMaxClosuresPerPixel이다. 값이 플랫폼 프로필마다 있으므로 플랫폼 상한도 이 칸이다.
    ROCKS_PROPERTY() uint32 layeredClosuresPerPixel = 4;
    // 정적 조명을 쓰는지다(UE r.AllowStaticLighting, Renderer 30.6.4절 RS7e1). 끄면 라이트맵을 읽는
    // base pass 셰이더를 쿠킹하지 않고, 굽기를 거부하고, 구운 조명이 있어도 읽지 않는다(모든 광원을
    // 동적으로 그린다).
    ROCKS_PROPERTY() bool allowStaticLighting = true;
    // 광선이 맞은 자리에서 머티리얼을 평가하는 셰이더를 쿠킹하는지다(UE r.RayTracing, RayScene
    // 8.3.4절). 켜면 Radia의 히트 조명과 표면 시각화를 쓸 수 있고, 하드웨어 광선 추적이 있는
    // 형식에서 불투명·마스크 머티리얼마다 셰이더가 다섯까지 늘어난다. 끄면 광선은 surface cache의
    // 조명만 읽는다.
    ROCKS_PROPERTY() bool rayHitMaterials = false;
};

// 다층 표면 예산의 범위다(번역기 한도와 같다 — UE SUBSTRATE_MAX_CLOSURE_COUNT).
inline constexpr uint32 LayeredMinBytesPerPixel = 20;
inline constexpr uint32 LayeredMaxBytesPerPixel = 256;
inline constexpr uint32 LayeredMaxClosuresPerPixel = 8;

// 메시 거리장 쿠킹 설정이다(Docs/Design/Renderer 37.5a절 RDD4 — UE r.GenerateMeshDistanceFields·
// r.DistanceFields.MaxPerMeshResolution·r.DistanceFields.DefaultVoxelDensity).
//
// 사용 예(프로젝트 `Config/TargetProfiles/Windows.json5`):
//   {"meshDistanceFields": {"generate": true}}
ROCKS_STRUCT()
struct MeshDistanceFieldSettings {
    ROCKS_GENERATED_BODY()

    // 정적 메시마다 거리장을 만든다. 끄면 Radia를 쓸 수 없다(메시 하나만 켜는 것은 메시 설정
    // generateMeshDistanceField다).
    ROCKS_PROPERTY() bool generate = false;
    // 축마다의 voxel 상한이다. 메시의 해상도 배율이 1 이하면 절반이 상한이다.
    ROCKS_PROPERTY() uint32 maxMeshResolution = 256;
    // 배율 1인 메시의 cm마다의 voxel 수다.
    ROCKS_PROPERTY() float voxelDensity = 0.2f;
};

inline constexpr uint32 MeshDistanceFieldMinResolution = 16;
inline constexpr uint32 MeshDistanceFieldMaxResolution = 1024;
inline constexpr float MeshDistanceFieldMaxVoxelDensity = 10.0f;

// 대상 프로파일이다(10.2절 결정 2). 텍스처 칸은 12.14절(A5j), 셰이더 칸은 10.3절 1항(A4f1), 오디오
// 칸은 Docs/Design/AudioSystem 3.39절(AU5d), 셰이더 설정 칸은
// Docs/Design/Renderer 32.4절(RS9a2)이다.
ROCKS_STRUCT()
struct TargetProfile {
    ROCKS_GENERATED_BODY()

    explicit TargetProfile(Allocator& allocator) noexcept
        : id(allocator), graphicsBackends(allocator), previewGraphicsBackends(allocator),
          shaderFormats(allocator), textureLodGroups(allocator), meshLodGroups(allocator) {
    }

    // 프로파일 id다(파일 이름과 같다 — 파일에서 생략하면 읽기가 채운다).
    ROCKS_PROPERTY() String id;
    // 런타임이 시도하는 backend 순서다(비면 셰이더 없는 프로파일 — 장치·렌더러를 만들지 않는다).
    ROCKS_PROPERTY() Array<String> graphicsBackends;
    // 개발 미리보기 backend다(Docs/Design/Renderer 31.10절 RS8c2 — Rocks 확장, UE는 같은 RHI 아래
    // mobile 형식만 쿠킹한다). 형식은 shaderFormats에 두고 런타임 장치 시도 순서에는 들지 않는다.
    // 머티리얼·셰이더 쿠킹과 메시 색 형식은 두 목록을 보고 텍스처는 graphicsBackends만 본다. 예:
    // Windows 프로필에 ["OpenGL"]과 shaderFormats OpenGL: ["GLES31_PC"]면 GLES 미리보기 장치가
    // 쿠킹 머티리얼을 그린다.
    ROCKS_PROPERTY() Array<String> previewGraphicsBackends;
    // backend → 형식 목록이다(JSON은 통째 교체 — backend 목록과 반쪽만 덮여 엇갈리지 않게).
    ROCKS_PROPERTY() OrderedMap<String, ShaderFormatList> shaderFormats;
    ROCKS_PROPERTY() CookBulkCodec bulkCodec = CookBulkCodec::None;
    // 쿠킹 패키지 bulk 정렬이다(0이면 쿠킹 기본 4096, 아니면 2의 거듭제곱 8–65536).
    ROCKS_PROPERTY() uint32 bulkAlignment = 0;
    // 텍스처 LOD 그룹 표다(JSON은 키별 병합 — 프로젝트 파일이 그룹 하나의 칸 하나만 덮는다).
    ROCKS_PROPERTY(TextMapMergeByKey)
    OrderedMap<TextureGroup, TextureLodGroup> textureLodGroups;
    // R16·RG16·RGBA16 Unorm 텍스처를 표본할 수 있는지다(false면 같은 채널 수의 16F — Android).
    ROCKS_PROPERTY() bool textureNorm16Supported = true;
    // 선택 mip 쿠킹에 그룹 OptionalMaxLODSize 대신 쓸 품질 등급이다(UE
    // UTextureLODSettings::TextureGroupOptionalQualityLevel — 0–3이면 그 등급 상한, 그 밖은 쓰지
    // 않는다, AssetSystem 21.1 7).
    ROCKS_PROPERTY() int32 textureGroupOptionalQualityLevel = -1;
    // 오디오 쿠킹 재정의다(JSON은 칸별 병합 — 프로젝트 파일이 칸 하나만 덮는다).
    ROCKS_PROPERTY() AudioCookOverrides audioCook;
    // 머티리얼 하나의 셰이더 job 수 경고·오류 상한이다(Docs/Design/MaterialSystem 8.5절·12.8절
    // MS3e, MAS13 — 넘으면 MaterialShaderJobsOverLimit 경고·오류, 0이면 끔).
    ROCKS_PROPERTY() uint32 materialShaderJobWarning = 0;
    ROCKS_PROPERTY() uint32 materialShaderJobError = 0;
    // PrimaryAsset과 prefab 하나가 Hard 의존으로 함께 상주시키는 쿠킹 패키지 크기 합의 상한(KB)이다
    // (Docs/Design/SparksRelease.ko.md 4.2절 — 넘으면 오류 HardDependencyBudgetExceeded이고
    // 게시하지 않는다, 0이면 끔). 예: 65536이면 64 MB다. 늘 필요하지는 않은 에셋은 소프트 참조로
    // 바꾼다.
    ROCKS_PROPERTY() uint32 hardDependencyBudgetKb = 0;
    // 프로젝트 셰이더 설정이다(JSON은 칸별 병합 — 프로젝트 파일이 칸 하나만 덮는다).
    ROCKS_PROPERTY() ShaderSettings shaderSettings;
    // HQ 라이트맵(directional 계수 두 장·하늘 가림)을 쿠킹하는지다(UE 대상 플랫폼 기능
    // HighQualityLightmaps — Docs/Design/Ignis 14.6.9절). 엔진 프로파일 Android·IOS·IOSSimulator는
    // 셰이더 형식이 ES3.1급이라 거짓이다(SM5급 모바일 형식을 더하는 프로젝트는 이 칸도 덮는다).
    // 거짓이면 라이트맵 쿠킹 처리기(IG1c2부터)가 HQ 텍스처 참조를 빼고 그 텍스처는 쿠킹 대상이
    // 아니다.
    ROCKS_PROPERTY() bool highQualityLightmaps = true;
    // LQ 라이트맵 계수를 쿠킹하는지다(Rocks 확장 — UE는 플랫폼 기능 LowQualityLightmaps가 늘
    // 참이다). 둘 다 거짓이면 둘 다 뺀다(거부하지 않는다).
    ROCKS_PROPERTY() bool lowQualityLightmaps = true;
    // 메시 거리장 쿠킹이다(JSON은 칸별 병합).
    ROCKS_PROPERTY() MeshDistanceFieldSettings meshDistanceFields;
    // 정적 메시 LOD 그룹 테이블이다(Docs/Design/MeshAnimationAssets 5.8절). 키는 그룹 이름이고
    // 대소문자만 다른 이름은 같은 그룹이다. JSON은 키별 병합이다.
    ROCKS_PROPERTY(TextMapMergeByKey)
    OrderedMap<String, MeshLodGroup> meshLodGroups;
    // Polyte를 켠 정적 메시에 Polyte 데이터를 쿠킹한다(Docs/Design/Polyte 3.1절). 켜면 LOD 0은 줄인
    // 대체 메시가 된다. 끄면 켠 메시도 보통 메시로 쿠킹한다.
    ROCKS_PROPERTY() bool polyte = false;
    // Control Rig의 디버그 노드(선과 글을 그리는 노드)를 쿠킹한 프로그램에 남긴다(Docs/Design/
    // ControlRig 9.11절). 배포할 게임의 프로필에서 끄면 그 노드와 그 노드만 쓰던 계산이 빠진다.
    // 나머지 결과는 같다.
    ROCKS_PROPERTY() bool controlRigDebugNodes = true;
    // Plume 렌더러의 enabled binding이 static 거짓으로 풀리면 그 렌더러를 쿠킹 패키지에서 뺀다
    // (Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4절 — UE CVar
    // fx.Niagara.Renderer.CookOutStaticEnabledBinding). 끄면 그런 렌더러도 남고(실행 중 binding
    // 읽기가 끈다) 그 렌더러만 쓰던 머티리얼도 쿠킹한다. enabled가 거짓인 렌더러는 늘 뺀다.
    ROCKS_PROPERTY() bool plumeCookOutStaticDisabledRenderers = true;
};

// group의 그룹 값이다(표에 없으면 기본값).
ROCKS_TARGETPROFILES_API TextureLodGroup FindTextureLodGroup(const TargetProfile& profile,
                                                             TextureGroup group) noexcept;

// 설정 파일 크기 상한·프로파일 id 길이 상한이다(형식 id 길이 상한 ShaderFormatIdMaxBytes와
// 어휘·문법 함수는 매니페스트와 같은 출처 — AssetRuntime CookedManifest.h, 10.3.1절 A4f2 2번).
inline constexpr usize ConfigJsonMaxFileBytes = 1024 * 1024;
inline constexpr usize TargetProfileIdMaxBytes = 64;
// 엔진·프로젝트 설정 디렉터리 안의 상대 경로다.
inline constexpr StringView TargetProfileDirectory = "TargetProfiles";

// 설정 JSON 한 층을 읽은 결과다(실패한 단계와 JSON 문법 위치).
enum class ConfigJsonStage : uint8 {
    None,
    // 파일 크기 상한 초과(CapacityExceeded)·읽기 오류.
    File,
    // JSON 문법(line·column).
    Json,
    // 값 대입 진단(diagnostics).
    Text
};

struct ConfigJsonOutcome {
    // 파일이 있었는지다(없으면 아무것도 하지 않고 성공).
    bool existed = false;
    ConfigJsonStage stage = ConfigJsonStage::None;
    uint32 line = 0;
    uint32 column = 0;
};

// path의 JSON5(사람이 고치는 설정 파일 — Docs/Design/ConfigSystem.ko.md 4.1절)를 target에
// 대입한다(설정 층 하나 — 기본 TextCodecOptions, Map 병합은 필드 플래그만).
// 파일이 없으면 outcome.existed = false로 성공한다. 오류: 크기 상한 CapacityExceeded·읽기
// 오류(stage File), JSON5 문법 InvalidArgument(stage Json·line·column), 대입 진단
// InvalidArgument(stage Text — diagnostics), 게시·할당 실패(stage None). 실패하면 target은 바뀌지
// 않는다(대입 묶음은 게시 전에 버려진다).
ROCKS_TARGETPROFILES_API Result<void>
ApplyConfigJsonFile(Allocator& allocator, platform::FileSystem& files, StringView path,
                    const reflection_text::AssignmentTarget& target,
                    reflection_text::TextDiagnostics& diagnostics,
                    ConfigJsonOutcome& outcome) noexcept;

// 프로파일을 읽는 문맥이다. 모두 빌림이고 호출 동안 살아 있어야 한다. registry·access·types는
// TargetProfile 리플렉션 타입이 등록된 곳이다(ReflectionText import가 Registry를 요구한다 — 셰이더
// 도구도 ObjectRegistry 하나를 만든다).
struct TargetProfileContext {
    Allocator* allocator = nullptr;
    platform::FileSystem* files = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    TypeRegistry* types = nullptr;
    // 엔진 설정 디렉터리(`Engine/Config`)와 프로젝트 설정 디렉터리(`<Project>/Config` — 비면
    // 없음)다.
    StringView engineConfigDirectory{};
    StringView projectConfigDirectory{};
};

// 실패한 파일이다.
enum class TargetProfileFile : uint8 {
    None,
    EngineProfile,
    ProjectProfile
};

// 실패한 칸이다(AssetCooker CookConfigField의 같은 이름 값과 1:1).
enum class TargetProfileField : uint8 {
    None,
    File,
    Json,
    Text,
    Id,
    BulkAlignment,
    // 텍스처 LOD 그룹(index = 그룹 값 — Min > Max·음수 크기·음수 maxAniso·mipGen
    // FromTextureGroup).
    TextureLodGroup,
    // graphicsBackends(index = 번호 — 어휘 밖·중복·상한 초과는 상한 번호).
    GraphicsBackends,
    // shaderFormats(index = backend 번호(graphicsBackends 뒤 previewGraphicsBackends로 이어 센다) —
    // 형식 목록 없음·빔·형식 수 상한·형식 id 문법·전역 중복,
    // 단 목록에 없는 키는 Map 순서 번호, 셰이더 없는 프로파일의 빈 Map 아님은 0 — 판정
    // 순서는 10.3.1절).
    ShaderFormats,
    // audioCook(index = AudioCookFieldIndex — ResampleForDevice는 검사하지 않는다, Docs/Design/
    // AudioSystem 3.39.1절).
    AudioCook,
    // previewGraphicsBackends(index = 번호 — 어휘 밖·중복·graphicsBackends와 겹침, 두 목록 합 상한
    // 초과는 상한에 걸린 번호, 셰이더 없는 프로파일의 빈 목록 아님은 0).
    PreviewGraphicsBackends,
    // shaderSettings의 다층 표면 예산(index 0 layeredBytesPerPixel, 1 layeredClosuresPerPixel —
    // 범위 밖, LayeredSurface 8.4절).
    LayeredBudget,
    // meshDistanceFields(index 0 maxMeshResolution, 1 voxelDensity — 범위 밖, Renderer 37.5a절).
    MeshDistanceFields,
    // meshLodGroups(index = 테이블 차례 — 이름이 비었거나 None, 대소문자만 다른 이름이 앞에 있음,
    // 범위 밖 값, MeshAnimationAssets 5.8.1절).
    MeshLodGroup
};

struct TargetProfileFailure {
    // InvalidSetting(거부)이거나 None(읽기·할당 오류 — error).
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    ErrorCode error = ErrorCode::None;
    TargetProfileFile file = TargetProfileFile::None;
    TargetProfileField field = TargetProfileField::None;
    uint32 index = 0;
    // Json일 때 문법 오류 위치(1부터)다.
    uint32 line = 0;
    uint32 column = 0;
};

// id 프로파일을 읽는다: 엔진 파일(필수) → 프로젝트 파일(있으면) 순으로 대입하고 검증한다. out은
// 기본값에서 시작한다(id는 미리 채운다). 오류(InvalidArgument — failure의 code InvalidSetting): id
// 형식(`[A-Za-z0-9_]`, 1–64 byte), 엔진 파일 없음(error NotFound도 InvalidSetting), JSON 문법, 대입
// 진단(diagnostics), 파일의 id가 다름, bulkAlignment, 텍스처 LOD 그룹(12.14절), 셰이더 칸(10.3절
// 1항 구조 검증), 오디오 쿠킹 칸(rate 범위·배수 — AudioSystem 3.39.1절), 다층 표면 예산(범위 —
// LayeredSurface 8.4절). 파일 크기 상한 초과
// CapacityExceeded, 읽기 오류는 그 오류, 할당 실패. 실패하면 out은 정해지지 않는다.
ROCKS_TARGETPROFILES_API Result<void>
ReadTargetProfile(const TargetProfileContext& context, StringView id, TargetProfile& out,
                  reflection_text::TextDiagnostics& diagnostics,
                  TargetProfileFailure* failure) noexcept;

// 엔진 설정 폴더의 프로파일 id를 모두 out에 byte 순서로 둔다: engineConfigDirectory(엔진 Config
// 폴더)의 `TargetProfiles/<id>.json5` 파일 이름이다. 하위 폴더, 다른 확장자, id 형식이 아닌 이름은
// 건너뛴다. 파일 내용은 읽지 않는다. ReadTargetProfile이 엔진 파일을 요구하므로 이 목록이 고를 수
// 있는 id 전부다(편집기 플랫폼 목록 — Docs/Design/RocksStrata 29장 ST6d8). out은 먼저 비운다.
// 오류(out은 빈다): 폴더가 없음 NotFound, 그 밖의 파일 시스템 오류(FileErrorCode), 할당 실패.
//
// 사용 예:
//   Array<String> ids(allocator);
//   if (auto listed = ListTargetProfileIds(platform::PhysicalFileSystem(),
//   "D:/Rocks/Engine/Config",
//                                          ids);
//       listed) {
//       // ids: "Android", "IOS", "IOSSimulator", "Mac", "Windows"
//   }
ROCKS_TARGETPROFILES_API Result<void> ListTargetProfileIds(platform::FileSystem& files,
                                                           StringView engineConfigDirectory,
                                                           Array<String>& out) noexcept;

// 호스트 플랫폼 프로파일을 읽는다(10.3.1절 4번): platform이 비지 않았으면 그 이름(HostSettings
// 플랫폼 이름 재정의), 비면 HostConfig HostPlatformName()(Windows·Mac·Android)이다. 오류는
// ReadTargetProfile과 같다(엔진 프로파일 파일이 없는 플랫폼은 엔진 파일 없음).
ROCKS_TARGETPROFILES_API Result<void>
ReadHostTargetProfile(const TargetProfileContext& context, StringView platform, TargetProfile& out,
                      reflection_text::TextDiagnostics& diagnostics,
                      TargetProfileFailure* failure) noexcept;

// 검증한 프로필의 셰이더 칸을 매니페스트 backend 표로 바꿔 out을 채운다(10.3절 4항 —
// graphicsBackends 순서 뒤 previewGraphicsBackends 순서(preview 표시), backend마다 shaderFormats
// 순서). ReadTargetProfile을 통과한 프로필은 언제나 검증을 통과하는 표를 만든다(같은
// 상한·어휘·문법).
//
// 오류: 두 목록의 backend가 shaderFormats에 없으면 InvalidArgument(검증하지 않은 프로필),
// 할당 실패는 그 오류다. 실패하면 out은 정해지지 않는다.
ROCKS_TARGETPROFILES_API Result<void>
MakeCookedManifestBackends(Allocator& allocator, const TargetProfile& profile,
                           Array<CookedManifestBackend>& out) noexcept;

// 프로필 셰이더 설정의 매니페스트 비트다(CookedManifestShaderSetting* — Renderer 32.4절 RS9a2).
// 메시 거리장을 쿠킹했는지도 싣는다(Renderer 37.5a절 RDD8 — 런타임이 Radia를 쓸 수 있는지 고른다).
inline uint32 CookedManifestShaderSettingsOf(const TargetProfile& profile) noexcept {
    return (profile.shaderSettings.clearCoatBottomNormal
                ? CookedManifestShaderSettingClearCoatBottomNormal
                : 0u) |
           (profile.shaderSettings.irisNormal ? CookedManifestShaderSettingIrisNormal : 0u) |
           (profile.shaderSettings.forwardScreenSpaceReflections
                ? CookedManifestShaderSettingForwardScreenSpaceReflections
                : 0u) |
           (profile.meshDistanceFields.generate ? CookedManifestShaderSettingMeshDistanceFields
                                                : 0u) |
           (profile.shaderSettings.allowStaticLighting
                ? 0u
                : CookedManifestShaderSettingNoStaticLighting);
}

// 셰이더를 쿠킹하는 backend 수다(graphicsBackends + previewGraphicsBackends — 머티리얼 번역·셰이더
// 라이브러리 단계가 이 순서로 돈다, Docs/Design/Renderer 31.10절 RS8c2).
inline usize ShaderCookBackendCount(const TargetProfile& profile) noexcept {
    return profile.graphicsBackends.Size() + profile.previewGraphicsBackends.Size();
}

// index번째 셰이더 쿠킹 backend 이름이다(graphicsBackends 뒤 previewGraphicsBackends). index는
// ShaderCookBackendCount보다 작아야 한다.
inline const String& ShaderCookBackendAt(const TargetProfile& profile, usize index) noexcept {
    const usize shipped = profile.graphicsBackends.Size();
    return index < shipped ? profile.graphicsBackends[index]
                           : profile.previewGraphicsBackends[index - shipped];
}

// 프로필에 backend(어휘 이름)가 출시·미리보기 어느 목록에든 있는가(메시 색 형식 등 장치가 받는
// 데이터 판정).
ROCKS_TARGETPROFILES_API bool TargetProfileServesBackend(const TargetProfile& profile,
                                                         StringView backend) noexcept;

} // namespace rocks
