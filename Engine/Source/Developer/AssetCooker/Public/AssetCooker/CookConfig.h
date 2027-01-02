#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <ReflectionText/TextDiagnostics.h>
#include <TargetProfiles/TargetProfile.h>

// 쿠킹 설정이다(Docs/Design/AssetSystem 10절, 10.2절 결정 2·3 — A4a). 대상 프로파일(TargetProfile —
// TargetProfiles 모듈, 10.3.1절 A4f1)과 쿠킹 규칙(CookSettings — `Config/CookSettings.json5`)을
// ReflectionText ImportJson으로 읽는다(struct 재귀 멤버 병합·배열 통째 교체). 두 설정의 SHA-256은
// 쿠킹 매니페스트 헤더·cookKey 입력이다(NuggetKeyWriter WriteReflected — 필드 이름·타입·값).
//
// 사용 예:
//   CookConfigContext context{&allocator,   &files, &registry, access, &types,
//                             engineConfig, config, &layout};
//   TargetProfile profile(allocator);
//   TextDiagnostics diagnostics(allocator);
//   CookConfigFailure failure;
//   if (auto read = ReadTargetProfile(context, "Windows", profile, diagnostics, &failure); !read) {
//       /* failure.file·field·index, diagnostics의 위치 */
//   }
//   auto settingsHash = HashTargetProfile(context, profile);
namespace rocks {

class ProjectLayout;
class TypeRegistry;

// PrimaryAsset 규칙 하나다(UE FPrimaryAssetTypeInfo의 타입·Directories 대응): type(클래스 도구
// 이름 — 그 타입 또는 파생)이고 directories(논리 디렉터리, 끝 '/', 하나 이상) 중 하나 아래인 에셋이
// PrimaryAsset이다.
ROCKS_STRUCT()
struct PrimaryAssetRule {
    ROCKS_GENERATED_BODY()

    explicit PrimaryAssetRule(Allocator& allocator) noexcept
        : type(allocator), directories(allocator) {
    }

    ROCKS_PROPERTY() String type;
    ROCKS_PROPERTY() Array<String> directories;
};

// 쿠킹 규칙이다(10.2절 결정 3). 경로는 논리 경로(`/Game/A/B`) 또는 디렉터리(`/Game/A/` — 끝 '/',
// 재귀)다.
ROCKS_STRUCT()
struct CookSettings {
    ROCKS_GENERATED_BODY()

    explicit CookSettings(Allocator& allocator) noexcept
        : alwaysCook(allocator), neverCook(allocator), primaryAssets(allocator),
          renderPaths(allocator), cultures(allocator) {
    }

    ROCKS_PROPERTY() Array<String> alwaysCook;
    ROCKS_PROPERTY() Array<String> neverCook;
    ROCKS_PROPERTY() Array<PrimaryAssetRule> primaryAssets;
    // Soft 참조도 쿠킹 대상 폐포에 넣는다(기본 false — bundle 구성원은 이것과 무관하다).
    ROCKS_PROPERTY() bool cookSoftReferences = false;
    // 참이면 셰이더 라이브러리 단계가 개발 전용 퍼뮤테이션을 넣는다(기본 false — AssetSystem 10.3절
    // 2항). CookSettings SHA-256에 들어가고, 단계의 cookKey도 이 값을 담는다(10.3.1절 A4f3 1번).
    ROCKS_PROPERTY() bool cookDevelopmentShaders = false;
    // 참이면 HLOD 굽기 결과가 낡은 레벨의 쿠킹이 경고 대신 실패한다(Docs/Design/Hlod 5.4절). 내보낼
    // 판을 만들 때 켠다. HLOD를 구운 레벨의 쿠킹 키에만 든다.
    ROCKS_PROPERTY() bool failOnStaleHlod = false;
    // 쿠킹할 렌더 경로 이름("ForwardPlus"·"Deferred"·"DeferredLayered" — Docs/Design/Renderer
    // 25.2절, UE r.ForwardShading처럼 쓰지 않는 경로의 base pass 셰이더를 컴파일하지 않는다).
    // DeferredLayered는 GBuffer 대신 다층 표면 화소 데이터를 쓰는 Deferred다(LayeredSurface 8.4절
    // — 기능 adaptiveSurface가 없는 형식은 Deferred로 쿠킹한다). 비면 ForwardPlus다. 셰이더
    // 라이브러리 단계가 형식 사실 renderPaths로 옮긴다(ShaderSystem 12.2절 SSD25 개정 75). 순서는
    // 뜻이 없다(비트 집합) — 순서만 바꿔도 설정 파일 SHA가 바뀌어 재쿠킹 판정이 달라질 수 있으니 한
    // 순서(ForwardPlus, Deferred, DeferredLayered)로 쓴다.
    ROCKS_PROPERTY() Array<String> renderPaths;
    // 쿠킹할 언어별 에셋 판의 언어다(Docs/Design/Localization 6.5절 "LZ5d2b 구현 규칙" — UE
    // UProjectPackagingSettings::CulturesToStage). 원소는 정규화한 번역 언어 태그(예 "ko",
    // "pt-BR" — CheckLocalizedAssetCulture가 Valid)이고 중복이 없다. 판 언어 폴더는 이 언어
    // 하나라도 실행 중에 고를 수 있으면(SelectCultureFolders — "ko-KR"이면 "ko" 폴더도, "ko"면
    // "ko-KR" 폴더도) 쿠킹한다. 비면 판을 쿠킹하지 않는다.
    ROCKS_PROPERTY() Array<String> cultures;
};

// CookSettings::renderPaths의 비트(ShaderRenderPathBits)다. 비면 ForwardPlus다. 모르는
// 이름·중복이면 거짓이고 failedIndex에 순번을 둔다(LoadCookSettings가 같은 검사를 한다).
ROCKS_ASSETCOOKER_API bool CookRenderPathBits(const CookSettings& settings, uint32& bits,
                                              uint32& failedIndex) noexcept;

// 엔진 필수 에셋 하나다(Docs/Design/AssetSystem 10.4절 결정 1 — 엔진 코드가 고정 AssetId로 쥐는
// `/Engine` 에셋). path는 `/Engine/...` 논리 경로, id는 AssetId 텍스트(`{8-4-4-4-12}`), type은 대표
// 에셋 클래스의 도구 이름(그 타입 또는 파생)이다.
ROCKS_STRUCT()
struct EngineRequiredAsset {
    ROCKS_GENERATED_BODY()

    explicit EngineRequiredAsset(Allocator& allocator) noexcept
        : path(allocator), id(allocator), type(allocator) {
    }

    ROCKS_PROPERTY() String path;
    ROCKS_PROPERTY() String id;
    ROCKS_PROPERTY() String type;
};

// 엔진 콘텐츠 설정(`Engine/Config/EngineContent.json5` — 10.4절 결정 1)이다. 엔진이 정하고
// 프로젝트가 덮지 않는다. requiredAssets는 모든 쿠킹(프로젝트·엔진 전용)의 뿌리다.
ROCKS_STRUCT()
struct EngineContentSettings {
    ROCKS_GENERATED_BODY()

    explicit EngineContentSettings(Allocator& allocator) noexcept : requiredAssets(allocator) {
    }

    ROCKS_PROPERTY() Array<EngineRequiredAsset> requiredAssets;
};

// 설정 파일 크기 상한이다(TargetProfiles 설정 JSON 층과 같다).
inline constexpr usize CookConfigMaxFileBytes = ConfigJsonMaxFileBytes;
// 프로젝트 설정 디렉터리 안의 쿠킹 규칙 파일이다.
inline constexpr StringView CookSettingsFile = "CookSettings.json5";
// 엔진 설정 디렉터리 안의 엔진 콘텐츠 설정 파일이다(10.4절 — 필수).
inline constexpr StringView EngineContentFile = "EngineContent.json5";

// 설정을 읽는 문맥이다. 모두 빌림이고 호출 동안 살아 있어야 한다. registry·access·types는 설정
// struct의 리플렉션 타입이 등록된 곳이다(쿠커는 에디터 Registry를 쓴다).
struct CookConfigContext {
    Allocator* allocator = nullptr;
    platform::FileSystem* files = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    TypeRegistry* types = nullptr;
    // 엔진 설정 디렉터리(`Engine/Config`)와 프로젝트 설정 디렉터리(`<Project>/Config`)다.
    StringView engineConfigDirectory{};
    StringView projectConfigDirectory{};
    // 쿠킹 규칙의 경로를 읽는 프로젝트 배치다(ReadCookSettings가 쓴다 — 어떤 마운트가 있는지는
    // 배치가 안다, Docs/Design/AssetSystem 4.8절 3).
    const ProjectLayout* layout = nullptr;
};

// 실패한 파일이다.
enum class CookConfigFile : uint8 {
    None,
    EngineProfile,
    ProjectProfile,
    CookSettings,
    EngineContent
};

// EngineRequiredAsset의 칸 번호다(CookConfigFailure::item — RequiredAsset 거부).
enum class EngineRequiredAssetField : uint8 {
    Path = 0,
    Id = 1,
    Type = 2
};

// 실패한 칸이다.
enum class CookConfigField : uint8 {
    None,
    // 파일 크기 상한 초과(CapacityExceeded).
    File,
    // JSON 문법(line·column).
    Json,
    // 값 대입 진단(diagnostics — 모르는 키·타입·값).
    Text,
    Id,
    BulkAlignment,
    AlwaysCook,
    NeverCook,
    PrimaryAssetType,
    PrimaryAssetDirectory,
    // 텍스처 LOD 그룹(index = 그룹 값 — Min > Max·음수 크기·음수 maxAniso·mipGen
    // FromTextureGroup).
    TextureLodGroup,
    // 셰이더 칸(10.3절 1항 — TargetProfileField와 같은 뜻).
    GraphicsBackends,
    ShaderFormats,
    // 오디오 쿠킹 칸(Docs/Design/AudioSystem 3.39.1절 — TargetProfileField와 같은 뜻, index = 칸
    // 번호).
    AudioCook,
    // 엔진 필수 에셋(10.4절 — index = 항목 순번, item = EngineRequiredAssetField).
    RequiredAsset,
    // 렌더 경로 이름(index = 순번 — 모르는 이름·중복, Renderer 25.2절).
    RenderPaths,
    // 미리보기 backend(TargetProfileField와 같은 뜻 — Renderer 31.10절 RS8c2).
    PreviewGraphicsBackends,
    // 쿠킹할 언어(index = 순번, item = CheckLocalizedAssetCulture 판정 값 — 앞 원소와 같으면 0
    // Valid, Localization 6.5절 LZ5d2b).
    Cultures,
    // 다층 표면 예산(TargetProfileField와 같은 뜻 — LayeredSurface 8.4절).
    LayeredBudget,
    // 메시 거리장 설정(TargetProfileField와 같은 뜻 — Renderer 37.5a절).
    MeshDistanceFields,
    // 메시 LOD 그룹(TargetProfileField와 같은 뜻 — MeshAnimationAssets 5.8.1절).
    MeshLodGroup
};

// TargetProfiles 실패 칸·파일의 대응이다(같은 이름 값 1:1 — 10.3.1절).
ROCKS_ASSETCOOKER_API CookConfigField ToCookConfigField(TargetProfileField field) noexcept;
ROCKS_ASSETCOOKER_API CookConfigFile ToCookConfigFile(TargetProfileFile file) noexcept;

struct CookConfigFailure {
    // InvalidSetting(거부)이거나 None(읽기·할당 오류 — error).
    AssetDiagnosticCode code{};
    ErrorCode error = ErrorCode::None;
    CookConfigFile file = CookConfigFile::None;
    CookConfigField field = CookConfigField::None;
    // 배열 칸의 원소 순번이다(그 밖은 0).
    uint32 index = 0;
    // PrimaryAssetDirectory의 디렉터리 순번, RequiredAsset의 칸(EngineRequiredAssetField),
    // Cultures의 판정 값(LocalizedCultureFolder — 앞 원소와 같으면 0 Valid)이다(그 밖은 0).
    uint32 item = 0;
    // Json일 때 문법 오류 위치(1부터)다.
    uint32 line = 0;
    uint32 column = 0;
};

// id 프로파일을 읽는다(TargetProfiles ReadTargetProfile — 실패를 CookConfigFailure로 옮겨 담는다).
// 규칙·오류는 그 함수와 같다(텍스처 LOD 그룹 표만 키별 병합, 셰이더 칸 구조 검증).
ROCKS_ASSETCOOKER_API Result<void> ReadTargetProfile(const CookConfigContext& context,
                                                     StringView id, TargetProfile& out,
                                                     reflection_text::TextDiagnostics& diagnostics,
                                                     CookConfigFailure* failure) noexcept;

// 쿠킹 규칙을 읽는다(파일이 없으면 기본값). context.layout이 없으면 InvalidArgument다.
// 거부(InvalidSetting): JSON 문법, 대입 진단, 경로(논리 경로·디렉터리 규칙), PrimaryAsset
// 타입(등록된 Asset 파생 클래스가 아님)·디렉터리. 그 밖 오류는 ReadTargetProfile과 같다.
ROCKS_ASSETCOOKER_API Result<void> ReadCookSettings(const CookConfigContext& context,
                                                    CookSettings& out,
                                                    reflection_text::TextDiagnostics& diagnostics,
                                                    CookConfigFailure* failure) noexcept;

// 프로파일 출력 설정 SHA-256·쿠킹 규칙 SHA-256이다(WriteReflected — 칸 이름·타입·값, 칸을 더하면
// 바뀐다). 오류: 타입 미등록 NotFound, 할당 실패.
ROCKS_ASSETCOOKER_API Result<ContentHash> HashTargetProfile(const CookConfigContext& context,
                                                            const TargetProfile& profile) noexcept;
ROCKS_ASSETCOOKER_API Result<ContentHash> HashCookSettings(const CookConfigContext& context,
                                                           const CookSettings& settings) noexcept;

// 엔진 콘텐츠 설정을 읽는다(`<engineConfigDirectory>/EngineContent.json5` — 10.4절 결정 1). 파일은
// 필수다: 없으면 NotFound(failure: code InvalidSetting, file EngineContent, field None — 조용히 빈
// 목록으로 대체하지 않는다). 거부(InvalidSetting): JSON 문법·대입 진단(CookSettings와 같다),
// RequiredAsset(index = 항목, item = 칸): path가 `/Engine` 논리 경로가 아님·에디터 콘텐츠
// `/Engine/Editor/` 아래(10.5절 결정 4 — 영어 Log Error 한 줄), id 문법·null id, 같은 경로 키·같은
// id의 뒤 항목, type이 등록된 Asset 파생 클래스 도구 이름이 아님. 그 밖 오류는 ReadCookSettings와
// 같다.
//
// 사용 예:
//   EngineContentSettings content(allocator);
//   if (auto read = ReadEngineContentSettings(context, content, diagnostics, &failure); !read) {
//       /* failure.file == CookConfigFile::EngineContent */
//   }
ROCKS_ASSETCOOKER_API Result<void>
ReadEngineContentSettings(const CookConfigContext& context, EngineContentSettings& out,
                          reflection_text::TextDiagnostics& diagnostics,
                          CookConfigFailure* failure) noexcept;

// 엔진 콘텐츠 설정 SHA-256이다(매니페스트 헤더 engineContentSettings·부분 쿠킹 병합 조건 —
// HashCookSettings와 같은 규칙). 오류: 타입 미등록 NotFound, 할당 실패.
ROCKS_ASSETCOOKER_API Result<ContentHash>
HashEngineContentSettings(const CookConfigContext& context,
                          const EngineContentSettings& settings) noexcept;

// 경로 항목 하나의 형식이다(alwaysCook·neverCook·PrimaryAsset 디렉터리).
enum class CookPathKind : uint8 {
    Invalid,
    // 논리 경로 하나(`/Game/A/B`).
    Asset,
    // 디렉터리(끝 '/' — `/Game/`·`/Engine/`·`/Fishing/`은 그 마운트 전체, Docs/Design/AssetSystem
    // 4.7절·4.8절).
    Directory
};

// text의 형식을 판정한다(디렉터리는 끝 '/'를 뗀 경로가 layout의 마운트이거나 논리 경로 규칙을
// 지킨다 — 규칙 위반과 layout에 없는 마운트는 Invalid). 오류: 할당 실패 OutOfMemory(규칙 위반과
// 구분한다).
ROCKS_ASSETCOOKER_API Result<CookPathKind> ClassifyCookPath(const ProjectLayout& layout,
                                                            StringView text) noexcept;

} // namespace rocks
