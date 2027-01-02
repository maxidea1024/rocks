#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/NumericLimits.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 쿠킹 매니페스트 v3(`CookedManifest.rman`)다(Docs/Design/AssetSystem 10절, 10.1절 A1b·10.3절 4항
// A4f2·20.1 5). 쿠커(A4)가 모델을 만들어 WriteCookedManifest로 쓰고, 로더(A1c)가
// ReadCookedManifest로 읽어 패키지를 찾고(Find) 연 패키지를 CheckCookedPackage로 대조한다. backend
// 표·artifact 표(셰이더 라이브러리 등 비에셋 산출물)는 셰이더 쪽이 FindArtifact로 찾고
// CheckCookedArtifactFile로 대조한다. 서명 봉투(ContentSigning)는 검증한 같은 버퍼의 매니페스트
// byte를 reader에 넘긴다.
namespace rocks {

// 서명하지 않은 쿠킹 매니페스트 파일 이름이다(쿠킹 루트 바로 아래 — 쿠커가 쓰고 EngineAssets가
// 읽는다, 서명 봉투는 ContentEnvelopeFileName).
inline constexpr StringView CookedManifestFileName = "CookedManifest.rman";

// 매니페스트 magic이다(파일 앞 4 byte).
inline constexpr uint8 CookedManifestMagic[4] = {'R', 'M', 'A', 'N'};

// 이 reader·writer가 쓰는 형식 버전이다(다른 값은 UnsupportedVersion).
// 3: 항목의 sidecar 크기·SHA-256(AS 20.1 5 — 스트리밍 bulk).
// 4: 헤더의 엔진 콘텐츠 설정 SHA-256(AS 10.4절 — EngineContent.json5).
// 5: 항목의 선택 sidecar 크기·SHA-256(AS 21.1 4 — 선택 payload).
// 8: 헤더의 프로젝트 셰이더 설정 비트(Renderer 32.4절 RS9a2 — CookedManifestShaderSetting*).
// 9: 언어별 에셋 판 짝 테이블(Localization 6.5절 LZ5d2a — CookedManifest::localizedVariants).
// 10: 쿠킹한 문구 파일 테이블(Localization 7.6절 LZ5b2c3a — CookedManifest::texts).
// 11: 항목마다의 콘텐츠 해시와 헤더의 전체 콘텐츠 해시(GameNetworking 6.69절 —
//     CookedManifest::contentHash).
inline constexpr uint32 CookedManifestFormatVersion = 11;

// 파일 byte 상한이다.
inline constexpr uint64 CookedManifestMaxFileBytes = uint64{1} * 1024 * 1024 * 1024;

// 항목 수 상한이다.
inline constexpr uint32 CookedManifestMaxEntries = uint32{1} << 20;

// v9 언어별 에셋 판 짝 테이블의 행 수 상한이다(판도 항목이므로 항목 수 상한과 같다).
inline constexpr uint32 CookedManifestMaxLocalizedVariants = CookedManifestMaxEntries;

// v10 쿠킹한 문구 파일 테이블의 행 수(언어 수) 상한과 파일 하나의 byte 상한이다. byte 상한은 읽는
// 쪽의 상한(MaxCatalogBinaryBytes — Localization) 이하다(EngineAssets가 static_assert로 묶는다).
inline constexpr uint32 CookedManifestMaxTexts = 1024;
inline constexpr uint64 CookedTextMaxBytes = uint64{256} * 1024 * 1024;

// 쿠킹 루트 아래 문구 파일 폴더 이름이다(AppendCookedTextPath).
inline constexpr StringView CookedTextDirectoryName = "Localization";

// 항목당 bundle 수 상한이다.
inline constexpr uint32 CookedManifestMaxBundles = 256;

// bundle 하나의 구성원 수 상한이다(의존 상한과 같다 — 구성원은 그 항목의 의존 대상이다).
inline constexpr uint32 CookedManifestMaxBundleMembers = 131072;

// 항목당 런타임 의존 수 상한이다. 큰 레벨이 셀마다 만든 HLOD 에셋을 모두 가리킬 수 있게 정했다
// (Docs/Design/AssetSystem 10.1절 3, object import 상한과 같다).
inline constexpr uint32 CookedManifestMaxDependencies = 131072;

// 경로 힌트(논리 경로 — AS 4.2절) byte 상한이다.
inline constexpr uint32 CookedManifestMaxPathBytes = 256;

// 쿠킹한 문구 파일의 확장자다(TextCatalog CookedTextCatalogExtension과 같다).
inline constexpr StringView CookedTextExtension = ".textcat";

// v2 backend 표 상한이다(Docs/Design/AssetSystem 10.3절 4항 — A4f1의 TargetProfile 구조 검증이 같은
// 상수를 쓴다, 통과한 프로필은 늘 쓸 수 있는 매니페스트를 만든다).
inline constexpr uint32 CookedManifestMaxBackends = 8;
inline constexpr uint32 CookedManifestMaxFormatsPerBackend = 16;

// v2 artifact 표 상한과 artifact 파일 하나의 byte 상한이다(10.3절 4항).
inline constexpr uint32 CookedManifestMaxArtifacts = 4096;
inline constexpr uint64 CookedArtifactMaxBytes = uint64{4} * 1024 * 1024 * 1024;

// 셰이더 형식 id(`[A-Z0-9_]`)의 byte 상한이다.
inline constexpr usize ShaderFormatIdMaxBytes = 64;

// artifact 이름이다(엔진 셰이더 라이브러리·프로젝트 셰이더 라이브러리 — 10.3절 4항).
inline constexpr StringView CookedArtifactEngineName = "Engine";
inline constexpr StringView CookedArtifactProjectName = "Project";

// 비에셋 산출물 종류다(0은 쓰지 않는다 — 손상 판정).
enum class CookArtifactKind : uint8 {
    // 셰이더 라이브러리(`Shaders/<이름>-<형식>-<hash>.rshl`)다.
    ShaderLibrary = 1,
    // Sparks 프로그램 묶음(`Scripts/Project-<구분>-<hash>.sparkpack` — Docs/Design/SparksRelease
    // 3·4절)이다. 형식 칸은 셰이더 형식이 아니라 아래 구분이고 backend 표와 무관하다.
    ScriptProgram = 2
};

// ScriptProgram의 구분(뺀 코드)이다. All은 빼지 않은 것, NoServer는 서버 코드를 뺀 것(Client 타깃),
// NoClient는 클라이언트 코드를 뺀 것(Server 타깃)이다.
inline constexpr StringView CookedScriptProgramAll = "ALL";
inline constexpr StringView CookedScriptProgramNoServer = "NO_SERVER";
inline constexpr StringView CookedScriptProgramNoClient = "NO_CLIENT";

// 프로그램 묶음 파일을 두는 쿠킹 루트 아래 폴더와 확장자다.
inline constexpr StringView CookedScriptsDirectoryName = "Scripts";
inline constexpr StringView CookedScriptsExtension = ".sparkpack";

// backend 이름 어휘다(`D3D12`·`D3D11`·`Vulkan`·`Metal`·`OpenGL` — 구현 여부와 무관, 대소문자 구분,
// 10.3절 1항). TargetProfile 구조 검증과 매니페스트 검증이 같은 함수를 쓴다.
ROCKS_ASSETRUNTIME_API bool IsKnownGraphicsBackend(StringView name) noexcept;

// 셰이더 형식 id 문법(`[A-Z0-9_]`, 1–ShaderFormatIdMaxBytes byte)이다.
ROCKS_ASSETRUNTIME_API bool IsValidShaderFormatId(StringView id) noexcept;

// 항목 flags 비트다.
enum class CookedManifestFlags : uint32 {
    None = 0,
    // CookSettings PrimaryAsset 규칙이 고른 에셋이다(bundle을 가질 수 있다).
    PrimaryAsset = 1u << 0
};

// 정의된 flags 비트 전체다.
inline constexpr uint32 CookedManifestFlagsMask = 1;

// 헤더 셰이더 설정 비트다(v8 — 프로필 shaderSettings, Docs/Design/Renderer 32.4절 RS9a2). 런타임이
// 렌더러 설정(RendererDesc)과 엔진 셰이더 퍼뮤테이션을 이 값으로 고른다. 그 밖의 bit는 손상이다.
inline constexpr uint32 CookedManifestShaderSettingClearCoatBottomNormal = 1u << 0;
// Eye 홍채 법선(32.10.4절 RS9b5b — UE r.IrisNormal)이다.
inline constexpr uint32 CookedManifestShaderSettingIrisNormal = 1u << 1;
// Forward+ screen-space 반사(34.2절 RS10d — UE r.Mobile.ScreenSpaceReflections)다.
inline constexpr uint32 CookedManifestShaderSettingForwardScreenSpaceReflections = 1u << 2;
// 정적 메시 거리장을 쿠킹했는지다(37.5a절 RD1 — 셰이더를 바꾸지 않고 Radia를 쓸 수 있는지만
// 정한다).
inline constexpr uint32 CookedManifestShaderSettingMeshDistanceFields = 1u << 3;
// 정적 조명을 쓰지 않는다(30.6.4절 RS7e1 — UE r.AllowStaticLighting 0). 기본이 켬이라 끌 때 켜진다.
inline constexpr uint32 CookedManifestShaderSettingNoStaticLighting = 1u << 4;
inline constexpr uint32 CookedManifestShaderSettingsMask =
    CookedManifestShaderSettingClearCoatBottomNormal | CookedManifestShaderSettingIrisNormal |
    CookedManifestShaderSettingForwardScreenSpaceReflections |
    CookedManifestShaderSettingMeshDistanceFields | CookedManifestShaderSettingNoStaticLighting;

// 진단의 위반 칸이다(AssetDiagnostic::section에 둔다 — AS 10.1절 2). 패키지 진단의 섹션 번호와
// 겹치지 않게 100부터다.
enum class CookedManifestField : uint32 {
    File = 100,
    Magic,
    FormatVersion,
    Crc,
    EntryCount,
    ProfileId,
    ProfileSettings,
    CookSettings,
    CookerVersion,
    EngineVersion,
    AssetId,
    TypeId,
    PathHint,
    PackageHash,
    PackageBytes,
    BulkRawBytes,
    CookKey,
    Flags,
    BundleCount,
    Bundle,
    DependencyCount,
    Dependency,
    // 패키지 대조(CheckCookedPackage) 전용 칸이다.
    PackageKind,
    PackageProfile,
    PackageDependencies,
    // bundle 구성원 개수 칸과 구성원(AS 10.1절 5 — A1d 개정)이다.
    BundleMemberCount,
    BundleMember,
    // v2 backend 표(detail = backend 번호)다.
    Backend,
    ShaderFormat,
    // v2 artifact 표(detail = artifact 번호)다.
    ArtifactKind,
    ArtifactName,
    ArtifactFormat,
    ArtifactBytes,
    ArtifactOrder,
    // 개수 칸이다(BackendCount·ArtifactCount는 CookedManifestNoEntry, FormatCount는 backend 번호).
    BackendCount,
    FormatCount,
    ArtifactCount,
    // artifact SHA-256(reader 잘림·런타임 파일 대조)과 cookKey(reader 잘림)다.
    ArtifactHash,
    ArtifactCookKey,
    // v3 항목의 sidecar 크기·SHA-256(reader 잘림·0 규칙·패키지 대조 — AS 20.1 5)이다.
    SidecarBytes,
    SidecarHash,
    // v4 헤더의 엔진 콘텐츠 설정 SHA-256(AS 10.4절)이다.
    EngineContentSettings,
    // v5 항목의 선택 sidecar 크기·SHA-256(reader 잘림·0 규칙·패키지 대조 — AS 21.1 4)이다.
    OptionalSidecarBytes,
    OptionalSidecarHash,
    // v8 헤더의 셰이더 설정 비트(정의 밖 bit — Renderer 32.4절 RS9a2)다.
    ShaderSettings,
    // v9 언어별 에셋 판 짝 테이블(Localization 6.5절 LZ5d2a — detail = 행 번호, 개수는
    // CookedManifestNoEntry)이다: 개수, 정렬·중복, 언어 태그, 원본, 판, 대표 타입.
    LocalizedVariantCount,
    LocalizedVariantOrder,
    LocalizedVariantCulture,
    LocalizedVariantSource,
    LocalizedVariantTarget,
    LocalizedVariantType,
    // v10 쿠킹한 문구 파일 테이블(Localization 7.6절 LZ5b2c3a — detail = 행 번호, 개수는
    // CookedManifestNoEntry)이다: 개수, 언어 태그, 크기, 해시(reader 잘림), 정렬·중복.
    TextCount,
    TextCulture,
    TextBytes,
    TextHash,
    TextOrder,
    // v11 콘텐츠 해시(GameNetworking 6.69절)다: 헤더의 전체 해시(reader 잘림, 항목에서 다시 구한
    // 값과 다름)와 항목의 해시(reader 잘림)다.
    TotalContentHash,
    EntryContentHash
};

// 헤더 칸 진단의 detail 값이다(항목 번호가 없다).
inline constexpr uint64 CookedManifestNoEntry = NumericLimits<uint64>::Max();

// 런타임 의존 하나다(kind는 Hard·Soft만 — 패키지 PackageDependencyKind와 같은 값).
struct CookedManifestDependency {
    AssetId asset{};
    PackageDependencyKind kind = PackageDependencyKind::Hard;
};

// PrimaryAsset bundle 하나다(AS 10.1절 5 — UE FAssetBundleData의 bundle별 에셋 목록 대응). 그
// bundle을 로드할 때 대표 에셋과 함께 로드할 구성원이고, 구성원은 그 항목의 런타임 의존 대상이다.
struct CookedManifestBundle {
    explicit CookedManifestBundle(Allocator& allocator) noexcept
        : name(allocator), members(allocator) {
    }

    CookedManifestBundle(CookedManifestBundle&&) noexcept = default;
    CookedManifestBundle& operator=(CookedManifestBundle&&) noexcept = default;
    CookedManifestBundle(const CookedManifestBundle&) = delete;
    CookedManifestBundle& operator=(const CookedManifestBundle&) = delete;

    String name;
    // AssetId 엄격 오름차순이다.
    Array<AssetId> members;
};

// 쿠킹한 패키지 하나의 항목이다.
struct CookedManifestEntry {
    explicit CookedManifestEntry(Allocator& allocator) noexcept
        : pathHint(allocator), bundles(allocator), dependencies(allocator) {
    }

    CookedManifestEntry(CookedManifestEntry&&) noexcept = default;
    CookedManifestEntry& operator=(CookedManifestEntry&&) noexcept = default;
    CookedManifestEntry(const CookedManifestEntry&) = delete;
    CookedManifestEntry& operator=(const CookedManifestEntry&) = delete;

    AssetId asset{};
    // 대표 에셋(export 1)의 타입이다.
    TypeId type{};
    // 논리 경로 힌트다(AS 4.2절 — 영속 참조는 언제나 AssetId).
    String pathHint;
    ContentHash packageHash{};
    uint64 packageBytes = 0;
    // 패키지 안 bulk entry의 rawBytes 합이다(로더의 PackageLoadOptions::maxBulkRawBytes — AS 5.7절
    // 11). sidecar entry는 넣지 않는다(상주하지 않는다 — AS 20.1 4).
    uint64 bulkRawBytes = 0;
    // 패키지 sidecar 파일의 크기·SHA-256이다(없으면 0 — AS 20.1 5).
    uint64 sidecarBytes = 0;
    ContentHash sidecarHash{};
    // 패키지 선택 sidecar 파일의 크기·SHA-256이다(없으면 0 — AS 21.1 4, 런타임에는 없어도 된다).
    uint64 optionalSidecarBytes = 0;
    ContentHash optionalSidecarHash{};
    ContentHash cookKey{};
    // 서버와 클라이언트가 같아야 하는 저장 내용의 해시다(v11 — GameNetworking 6.69절). 레벨과
    // prefab만 갖고 나머지는 0이다. 쿠킹 대상과 압축이 달라도 같다.
    ContentHash contentHash{};
    // CookedManifestFlags 비트 합이다.
    uint32 flags = 0;
    // PrimaryAsset bundle이다(이름 byte 엄격 오름차순).
    Array<CookedManifestBundle> bundles;
    // (asset, kind) 엄격 오름차순이다.
    Array<CookedManifestDependency> dependencies;
};

// backend 칸 flags의 미리보기 bit다(v7 — 프로필 previewGraphicsBackends, Docs/Design/Renderer
// 31.10절 RS8c2). 그 밖의 bit는 손상이다.
inline constexpr uint8 CookedManifestBackendPreview = 1u;

// 쿠킹한 그래픽 backend 하나다(프로필 `graphicsBackends` 순서 뒤 `previewGraphicsBackends`
// 순서, formats는 그 backend의
// `shaderFormats` 순서 — 런타임 형식 선택이 쿠킹 결과로 고른다, 10.3절 4항).
struct CookedManifestBackend {
    explicit CookedManifestBackend(Allocator& allocator) noexcept
        : name(allocator), formats(allocator) {
    }

    CookedManifestBackend(CookedManifestBackend&&) noexcept = default;
    CookedManifestBackend& operator=(CookedManifestBackend&&) noexcept = default;
    CookedManifestBackend(const CookedManifestBackend&) = delete;
    CookedManifestBackend& operator=(const CookedManifestBackend&) = delete;

    String name;
    // 개발 미리보기 backend다(런타임 장치 시도 순서에 들지 않는다). 표에서 미리보기 backend는
    // 출시 backend 뒤에만 온다.
    bool preview = false;
    Array<String> formats;
};

// 비에셋 산출물 파일 하나다. 경로는 칸이 아니라 AppendCookedArtifactPath로 계산한다(내용 주소).
struct CookedManifestArtifact {
    explicit CookedManifestArtifact(Allocator& allocator) noexcept
        : name(allocator), formatId(allocator) {
    }

    CookedManifestArtifact(CookedManifestArtifact&&) noexcept = default;
    CookedManifestArtifact& operator=(CookedManifestArtifact&&) noexcept = default;
    CookedManifestArtifact(const CookedManifestArtifact&) = delete;
    CookedManifestArtifact& operator=(const CookedManifestArtifact&) = delete;

    CookArtifactKind kind = CookArtifactKind::ShaderLibrary;
    // CookedArtifactEngineName 또는 CookedArtifactProjectName이다.
    String name;
    // backend 표에 있는 셰이더 형식 id다(ScriptProgram은 CookedScriptProgram* 구분).
    String formatId;
    uint64 bytes = 0;
    ContentHash hash{};
    // 만든 단계가 정의하는 재사용 키다(10.3절 6항).
    ContentHash cookKey{};
};

// 언어별 에셋 판 짝 하나다(v9 — Docs/Design/Localization 6.5절 LZ5d2a). 원본 에셋을 그 언어로
// 로드할 때 판 에셋을 대신 읽는다(LZ5d3 — AssetManager 해석기가 언어 사슬로 고른다). 판은 제
// AssetId를 가진 따로인 에셋이고, 둘 다 매니페스트 항목이며 대표 타입이 같다.
//
// 사용 예(쿠커):
//   CookedManifestLocalizedVariant row(allocator);
//   row.source = intro;      // /Game/Audio/Intro
//   row.variant = introKo;   // /Game/Localized/ko/Audio/Intro
//   if (auto named = row.culture.TryAssign("ko"); !named) { ... }
struct CookedManifestLocalizedVariant {
    explicit CookedManifestLocalizedVariant(Allocator& allocator) noexcept : culture(allocator) {
    }

    CookedManifestLocalizedVariant(CookedManifestLocalizedVariant&&) noexcept = default;
    CookedManifestLocalizedVariant& operator=(CookedManifestLocalizedVariant&&) noexcept = default;
    CookedManifestLocalizedVariant(const CookedManifestLocalizedVariant&) = delete;
    CookedManifestLocalizedVariant& operator=(const CookedManifestLocalizedVariant&) = delete;

    AssetId source{};
    // 정규화한 번역 언어 태그다(원문 언어·pseudo·모르는 언어가 아니다 — 예 "ko", "pt-BR").
    String culture;
    AssetId variant{};
};

// 쿠킹한 문구 파일(`.textcat`) 하나다(v10 — Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙").
// 경로는 칸이 아니라 AppendCookedTextPath로 계산한다(내용 주소). 읽는 쪽(TextCatalog의
// TextService — 행을 CookedTextFile 값으로 받는다)은 연 byte를 크기, 해시 차례로 대조한 뒤 같은
// byte를 쓴다.
//
// 사용 예(쿠커):
//   CookedManifestText row(allocator);
//   row.bytes = file.Size();
//   row.hash = ContentHasher::Hash(file);
//   if (auto named = row.culture.TryAssign("ko"); !named) { ... }
struct CookedManifestText {
    explicit CookedManifestText(Allocator& allocator) noexcept : culture(allocator) {
    }

    CookedManifestText(CookedManifestText&&) noexcept = default;
    CookedManifestText& operator=(CookedManifestText&&) noexcept = default;
    CookedManifestText(const CookedManifestText&) = delete;
    CookedManifestText& operator=(const CookedManifestText&) = delete;

    // 정규화한 언어 태그다(원문 언어 "en" 포함 — pseudo·모르는 언어가 아니다, 예 "ko", "pt-BR").
    String culture;
    uint64 bytes = 0;
    ContentHash hash{};
};

// artifact 표의 정렬 순서다: kind 값 → 이름 byte 순 → formatId byte 순(검증·FindArtifact·쿠커
// 병합이 같은 함수를 쓴다).
ROCKS_ASSETRUNTIME_API bool CookedArtifactLess(const CookedManifestArtifact& left,
                                               const CookedManifestArtifact& right) noexcept;

// 매니페스트 모델이다. entries는 AssetId 엄격 오름차순, artifacts는 CookedArtifactLess 엄격
// 오름차순이다.
struct ROCKS_ASSETRUNTIME_API CookedManifest {
    explicit CookedManifest(Allocator& allocator) noexcept
        : profileId(allocator), backends(allocator), entries(allocator), artifacts(allocator),
          localizedVariants(allocator), texts(allocator) {
    }

    CookedManifest(CookedManifest&&) noexcept = default;
    CookedManifest& operator=(CookedManifest&&) noexcept = default;
    CookedManifest(const CookedManifest&) = delete;
    CookedManifest& operator=(const CookedManifest&) = delete;

    String profileId;
    ContentHash profileSettings{};
    ContentHash cookSettings{};
    // 엔진 콘텐츠 설정(`Engine/Config/EngineContent.json5`)의 SHA-256이다(AS 10.4절 결정 4).
    ContentHash engineContentSettings{};
    // 모든 항목의 contentHash를 묶은 값이다(v11 — ComputeCookedContentHash). 게임 서버와
    // 클라이언트가 접속할 때 견준다. 0이면 값이 없다(에디터 원천 모드).
    ContentHash contentHash{};
    // 프로젝트 셰이더 설정 비트다(v8 — CookedManifestShaderSetting*, 프로필 shaderSettings).
    uint32 shaderSettings = 0;
    uint32 cookerVersion = 0;
    // 진단용이다(병합·로드 판정에 쓰지 않는다 — AS 10절).
    EngineVersion cookedBy{};
    // 셰이더 없는 프로필이면 비어 있다.
    Array<CookedManifestBackend> backends;
    Array<CookedManifestEntry> entries;
    Array<CookedManifestArtifact> artifacts;
    // v9 언어별 에셋 판 짝 테이블이다((source GuidLess, culture byte) 엄격 오름차순 — 판이 없으면
    // 비어 있다).
    Array<CookedManifestLocalizedVariant> localizedVariants;
    // v10 쿠킹한 문구 파일 테이블이다(culture byte 엄격 오름차순). 문구를 넘기지 않은 쿠킹이면 비어
    // 있다 — 원문 언어 행이 있는지는 읽는 쪽이 본다.
    Array<CookedManifestText> texts;

    // asset의 항목이다(이진 탐색 — entries가 정렬되어 있어야 한다). 없으면 null이다. 반환 포인터는
    // entries가 바뀌기 전까지 유효하다.
    const CookedManifestEntry* Find(AssetId asset) const noexcept;

    // backend 표·artifact 표다(10.3절 8항 — 셰이더 쪽이 실행 장치에 맞는 형식을 고른다).
    Span<const CookedManifestBackend> Backends() const noexcept {
        return Span<const CookedManifestBackend>(backends.Data(), backends.Size());
    }

    Span<const CookedManifestArtifact> Artifacts() const noexcept {
        return Span<const CookedManifestArtifact>(artifacts.Data(), artifacts.Size());
    }

    // (kind, name, formatId)의 artifact다(이진 탐색 — artifacts가 정렬되어 있어야 한다). 없으면
    // null이다. 반환 포인터는 artifacts가 바뀌기 전까지 유효하다.
    //
    // 사용 예:
    //   const CookedManifestArtifact* engine = manifest.FindArtifact(
    //       CookArtifactKind::ShaderLibrary, CookedArtifactEngineName, "D3D12_SM6");
    const CookedManifestArtifact* FindArtifact(CookArtifactKind kind, StringView name,
                                               StringView formatId) const noexcept;

    // culture(정규화한 태그)의 문구 행이다(이진 탐색 — texts가 정렬되어 있어야 한다). 없으면
    // null이다. 언어 사슬은 보지 않는다. 반환 포인터는 texts가 바뀌기 전까지 유효하다. 예:
    //   const CookedManifestText* source = manifest.FindText("en");
    const CookedManifestText* FindText(StringView culture) const noexcept;
};

// 항목 from을 out으로 깊은 복사한다(경로 힌트·bundle·의존 — out이 만들어질 때 받은 allocator를
// 쓴다). 에디터 원천이 쿠킹 결과 항목을 로더·client 표로 옮길 때 쓴다(AS 22.4절). 예:
//   CookedManifestEntry copy(allocator);
//   if (auto copied = CopyCookedManifestEntry(entry, copy); !copied) { ... }
// 오류: 할당 실패는 그 오류이고 out은 빈 항목이 된다.
ROCKS_ASSETRUNTIME_API Result<void> CopyCookedManifestEntry(const CookedManifestEntry& from,
                                                            CookedManifestEntry& out) noexcept;

// 두 항목의 모든 칸(id·타입·경로 힌트·크기·SHA·cookKey·콘텐츠 해시·flags·bundle·의존)이
// 같은지다(AS 22.4절 1 — 같은 항목은 로더 표를 바꾸지 않는다).
ROCKS_ASSETRUNTIME_API bool SameCookedManifestEntry(const CookedManifestEntry& left,
                                                    const CookedManifestEntry& right) noexcept;

// contentHash가 0이 아닌 항목의 (에셋 id, contentHash)를 entries 순서로 묶은 해시다. 항목 하나를
// 더하거나 빼도 달라지고, 그런 항목이 없어도 0이 아니다. entries는 AssetId 순이어야 한다. 쿠커가
// 병합까지 끝낸 항목으로 구해 헤더에 둔다. 예:
//   manifest.contentHash = ComputeCookedContentHash(manifest);
ROCKS_ASSETRUNTIME_API ContentHash
ComputeCookedContentHash(const CookedManifest& manifest) noexcept;

// 모델을 AS 10.1절·10.3절 4항 규칙(헤더 → backend 표 → 항목 칸 → 항목 사이 → artifact 표 → 판
// 짝 테이블 — Localization 6.5절 LZ5d2a → 문구 테이블 — 7.6절 LZ5b2c3a → 전체 콘텐츠 해시)으로
// 검증한다. 전체 콘텐츠 해시는 ComputeCookedContentHash와 같아야 하고, 0이면 해시를 가진 항목이
// 없어야 한다. scratch는
// 경로 힌트·bundle 비교 키와 판 짝 variant 정렬의 임시 저장소다(반환 전에 돌려준다).
//
// 오류: 위반은 CorruptPackage / InvalidArgument(section = CookedManifestField, detail = 항목·
// artifact·판 짝 행 번호 또는 CookedManifestNoEntry, asset·related), scratch 할당 실패는 진단
// None과 그 오류다.
ROCKS_ASSETRUNTIME_API Result<void>
ValidateCookedManifest(const CookedManifest& manifest, Allocator& scratch,
                       AssetDiagnostic* failure = nullptr) noexcept;

// 모델을 검증한 뒤 out을 그 매니페스트 byte로 바꾼다(AS 10.1절 1 — 같은 모델이면 같은 byte). 게시
// (임시 파일·Flush·Replace)는 호출자(쿠커) 몫이다.
//
// 오류: ValidateCookedManifest의 위반은 InvalidArgument(진단은 같다 — 쓰지 않는다), 파일이
// CookedManifestMaxFileBytes를 넘으면 CapacityExceeded, 할당 실패는 그 오류다. 실패하면 out은
// 그대로다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteCookedManifest(allocator, manifest, bytes, &failure); !written) { ... }
ROCKS_ASSETRUNTIME_API Result<void>
WriteCookedManifest(Allocator& allocator, const CookedManifest& manifest, Array<uint8>& out,
                    AssetDiagnostic* failure = nullptr) noexcept;

// 매니페스트 byte를 검증하고 모델로 푼다(AS 10.1절 2의 순서). 결과는 bytes를 빌리지 않는다.
//
// 오류: formatVersion이 CookedManifestFormatVersion이 아니면 UnsupportedVersion / Unsupported, 그
// 밖의 위반(magic·CRC·칸·항목 사이 규칙·남는 byte)은 CorruptPackage / CorruptData, 할당 실패는 진단
// None과 그 오류다.
//
// 사용 예:
//   auto manifest = ReadCookedManifest(allocator, bytes.View(), &failure);
//   const CookedManifestEntry* entry = manifest ? manifest.Value().Find(id) : nullptr;
ROCKS_ASSETRUNTIME_API Result<CookedManifest>
ReadCookedManifest(Allocator& allocator, Span<const uint8> bytes,
                   AssetDiagnostic* failure = nullptr) noexcept;

// 로더 시작 대조다: 매니페스트 profileId가 실행 프로파일과 다르면 IncompatibleCook / Unsupported
// (section = ProfileId)다.
ROCKS_ASSETRUNTIME_API Result<void>
CheckCookedManifestProfile(const CookedManifest& manifest, StringView runtimeProfile,
                           AssetDiagnostic* failure = nullptr) noexcept;

// 부분 쿠킹 병합 대조다: profileId·profileSettings·cookSettings·engineContentSettings·
// cookerVersion이 모두 같아야 하고,
// 아니면 IncompatibleCook / Unsupported(section = 처음 다른 칸)다.
ROCKS_ASSETRUNTIME_API Result<void>
CheckCookedManifestMerge(const CookedManifest& existing, const CookedManifest& incoming,
                         AssetDiagnostic* failure = nullptr) noexcept;

// 연 패키지를 항목과 대조한다(AS 10.1절 8): CheckCookedPackageFile(file 길이·SHA-256)을 먼저 하고
// 그다음 CheckCookedPackageContents(contents — file의 ReadPackage 결과)를 한다.
//
// 오류: 다르면 CorruptPackage / CorruptData(section = CookedManifestField, detail =
// CookedManifestNoEntry, asset = entry.asset, related = 의존 칸이면 처음 다른 자리의 대상)다.
ROCKS_ASSETRUNTIME_API Result<void> CheckCookedPackage(const CookedManifest& manifest,
                                                       const CookedManifestEntry& entry,
                                                       Span<const uint8> file,
                                                       const PackageContents& contents,
                                                       AssetDiagnostic* failure = nullptr) noexcept;

// 파일 쪽 대조다(AS 11.6절 3 — 로더가 해석 전에 부른다): file 길이 = packageBytes(PackageBytes),
// 해시 = packageHash(PackageHash). 오류는 CheckCookedPackage와 같다.
ROCKS_ASSETRUNTIME_API Result<void>
CheckCookedPackageFile(const CookedManifestEntry& entry, Span<const uint8> file,
                       AssetDiagnostic* failure = nullptr) noexcept;

// 내용 쪽 대조다(AS 11.6절 3 — 로더가 Prepare 뒤에 부른다): contents의 종류(PackageKind)·
// assetId(AssetId)·대표 에셋 타입(TypeId)·패키지 안 BulkIndex rawBytes 합(BulkRawBytes — sidecar
// entry는 빼고, 합이 u64를 넘으면 불일치)·Sidecar 섹션 fileBytes·hash(SidecarBytes·SidecarHash
// — 섹션이 없으면 sidecarBytes 0)·OptionalSidecar 섹션(OptionalSidecarBytes·OptionalSidecarHash —
// AS 21.1 4)·Summary 프로파일
// 칸(PackageProfile)·Dependencies(PackageDependencies — (asset, kind) 순서 배열이 같아야 한다)를
// manifest·entry와 본다. 오류는 CheckCookedPackage와 같다.
ROCKS_ASSETRUNTIME_API Result<void>
CheckCookedPackageContents(const CookedManifest& manifest, const CookedManifestEntry& entry,
                           const PackageContents& contents,
                           AssetDiagnostic* failure = nullptr) noexcept;

// 쿠킹 루트 기준 패키지 파일 경로(AS 4.2절 `Packages/<a>/<A>-<h>.rpkg`)를 out 뒤에 붙인다.
//
// 오류: out의 할당 실패는 그 오류다(실패하면 out 길이는 그대로가 아닐 수 있다 — 호출자가 버린다).
ROCKS_ASSETRUNTIME_API Result<void>
AppendCookedPackagePath(StringBuilderBase& out, AssetId asset,
                        const ContentHash& packageHash) noexcept;

// 쿠킹 루트 기준 sidecar 파일 경로(AS 20.1 3 `Packages/<a>/<A>-<h>.rbsc` — h = sidecar SHA-256 앞
// 16자, 패키지와 같은 디렉터리 규칙)를 out 뒤에 붙인다. 내용 주소라 다시 쿠킹하면 새 경로다.
//
// 사용 예:
//   StringBuilder<128> path(allocator);
//   path.TryAppend(root); path.TryAppendAscii('/');
//   AppendCookedSidecarPath(path, entry.asset, entry.sidecarHash);
//
// 오류: out의 할당 실패는 그 오류다(실패하면 out 길이는 그대로가 아닐 수 있다 — 호출자가 버린다).
ROCKS_ASSETRUNTIME_API Result<void>
AppendCookedSidecarPath(StringBuilderBase& out, AssetId asset,
                        const ContentHash& sidecarHash) noexcept;

// 쿠킹 루트 기준 선택 sidecar 파일 경로(AS 21.1 2 `Packages/<a>/<A>-<h>.rbso` — h = 선택 sidecar
// SHA-256 앞 16 hex)를 out에 덧붙인다. 오류: out 용량 부족.
ROCKS_ASSETRUNTIME_API Result<void>
AppendCookedOptionalSidecarPath(StringBuilderBase& out, AssetId asset,
                                const ContentHash& optionalSidecarHash) noexcept;

// 파일 종류의 경로다(Streaming → .rbsc, Optional → .rbso).
ROCKS_ASSETRUNTIME_API Result<void> AppendCookedSidecarPath(StringBuilderBase& out, AssetId asset,
                                                            const ContentHash& hash,
                                                            SidecarKind kind) noexcept;

// 쿠킹 루트 기준 artifact 파일 경로(`Shaders/<이름>-<formatId>-<hash 앞 16 hex>.rshl` — 10.3절
// 4항, ScriptProgram은 `Scripts/….sparkpack`)를 out 뒤에 붙인다. kind·이름·formatId 칸 규칙을 다시
// 본다(경로 조각이라 검증하지 않은 항목도 쿠킹 루트 밖을 가리키지 못한다).
//
// 오류: 칸 규칙 위반 InvalidArgument(out은 그대로), out의 할당 실패는 그 오류다(out 길이는 그대로가
// 아닐 수 있다 — 호출자가 버린다).
ROCKS_ASSETRUNTIME_API Result<void>
AppendCookedArtifactPath(StringBuilderBase& out, const CookedManifestArtifact& artifact) noexcept;

// 연 artifact 파일을 항목과 대조한다(10.3절 8항): 길이 = bytes(ArtifactBytes)를 먼저, 그다음
// 해시 = hash(ArtifactHash)를 본다.
//
// 오류: 다르면 CorruptPackage / CorruptData(section = 그 칸, detail = CookedManifestNoEntry,
// asset null)다.
ROCKS_ASSETRUNTIME_API Result<void>
CheckCookedArtifactFile(const CookedManifestArtifact& artifact, Span<const uint8> file,
                        AssetDiagnostic* failure = nullptr) noexcept;

// 쿠킹 루트 기준 문구 파일 경로(`Localization/<언어>-<hash 앞 16 hex>.textcat` — Localization 7.6절
// "LZ5b2c3 구현 규칙")를 out 뒤에 붙인다. culture 칸 규칙을 다시 본다(경로 조각이라 검증하지 않은
// 행도 쿠킹 루트 밖을 가리키지 못한다).
//
// 오류: culture 칸 규칙 위반 InvalidArgument(out은 그대로), out의 할당 실패는 그 오류다(out 길이는
// 그대로가 아닐 수 있다 — 호출자가 버린다).
ROCKS_ASSETRUNTIME_API Result<void> AppendCookedTextPath(StringBuilderBase& out,
                                                         const CookedManifestText& text) noexcept;

} // namespace rocks
