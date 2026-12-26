#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <Object/ObjectAccessContext.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 에디터 에셋 원천 호스트의 시작 인자다(Docs/Design/RocksStrata 39.3절 2, STD211·STD213·STD214).
// 호스트(EditorAssetSourceHost)가 이 칸으로 원천 전용 재료를 열고 원천을 만든다.
//
// 사용 예(Sandbox — 프로젝트 세션은 EditorAssetSourceProject):
//   EditorAssetSourceHostDesc desc;
//   desc.modules = &modules;
//   desc.types = &project.Types();
//   desc.names = &project.Names();
//   desc.layout = &project.Layout();
//   desc.index = &project.Index();
//   desc.configRegistry = &project.ConfigRegistry();
//   desc.configAccess = project.ConfigAccess();
//   desc.settings = &settings.Context();          // 처리기가 읽는 물리·navigation 설정
//   desc.deviceBackend = "D3D12";
//   desc.deviceShaderFormat = "D3D12_SM6";       // EngineShaderFormat(장치 backend)
//   desc.shaderTypes = &shaders.Registry();       // 첫 Tick 전 Freeze될 등록부(없으면 구독자 없음)
//   EditorAssetSourceHost host;
//   if (auto started = host.Start(desc); !started) { ... }
//
// 수명: 칸이 가리키는 것은 모두 빌림이고 호스트가 멈출 때까지 산다.
namespace rocks {

class AssetIndex;
class CookProcessorTable;
class MaterialShaderBundleTable;
class MaterialShaderSetRebuilder;
class ModuleLoader;
class NamePool;
class ObjectRegistry;
class ProjectLayout;
class ProjectPluginSet;
class ScriptClassCookSource;
class TypeRegistry;

namespace config {
class ConfigContext;
} // namespace config

namespace platform {
class FileSystem;
} // namespace platform

namespace shader {
class ShaderTypeRegistry;
} // namespace shader

// 원천 전용 hook 표에 hook을 거는 칸이다(AssetCommandlets AssetTypeHookSetup과 같은 꼴 — 호스트는
// 명령 모듈에 의존하지 않아 따로 둔다). registerHooks가 null이면 제품
// hook(RegisterProductTypeHooks) 이다. 등록 토큰은 tokens에 붙이고, 호스트가 표보다 먼저 놓는다.
struct EditorAssetSourceHookSetup {
    Result<void> (*registerHooks)(void* state, AssetTypeHookTable& table,
                                  Array<AssetTypeHookRegistration>& tokens) noexcept = nullptr;
    void* state = nullptr;
};

// 원천 전용 머티리얼 처리기의 구독자 재료다(EditorSourceMaterialBundlesDesc의 table·rebuilder·
// formats — MaterialSystem 11.6절 MDS-2). 모두 등록한 처리기 인스턴스의 것이다.
struct EditorSourceMaterialParts {
    MaterialShaderBundleTable* table = nullptr;
    MaterialShaderSetRebuilder* rebuilder = nullptr;
    Span<const shader::ShaderFormatFacts> formats{};
};

// 원천 전용 처리기 표에 처리기를 거는 칸이다(AssetCookProcessorSetup과 같은 꼴 + 머티리얼 재료).
// registerProcessors가 null이면 호스트가 제품 처리기 묶음(ProductCookProcessors)을 소유해
// RegisterProductCookProcessors로 등록하고 머티리얼 재료도 그 묶음의 것이다. 시험은 fixture 등록과
// state(호출자 소유 — 호스트보다 오래 산다)를 준다. materialParts는 state를 받아 원천 전용 머티리얼
// 처리기의 재료를 돌려준다(registerProcessors 뒤에 부른다). shaderTypes가 있는데 fixture 등록에
// materialParts가 없으면 Start가 InvalidArgument다. scriptClasses는 Sparks 클래스 쿠킹 공급을
// 처리기에 걸고(null이면) 떼는 함수다. scriptProgram이 있는데 fixture 등록에 없으면
// InvalidArgument다.
struct EditorAssetSourceProcessorSetup {
    Result<void> (*registerProcessors)(void* state, CookProcessorTable& table) noexcept = nullptr;
    void* state = nullptr;
    EditorSourceMaterialParts (*materialParts)(void* state) noexcept = nullptr;
    void (*scriptClasses)(void* state, const ScriptClassCookSource* source) noexcept = nullptr;
};

// 원천 패키지 집합의 Registry 문맥이다("EDSOURCE" — 셸 EditorAssetContext·명령
// CommandletAssetContext·프로젝트 세션 EditorAssetSourceProjectContext와 다르다).
inline constexpr ContextId EditorAssetSourceContext{0x4544534F55524345ull, 1};

// worker 수 상한이다(논리 프로세서 − 2개 — UI·렌더 lane 몫을 뺀다).
inline constexpr uint32 EditorAssetSourceWorkersMax = 64;

struct EditorAssetSourceHostDesc {
    // 서비스 표·쿠커 모듈 싣기다(필수).
    ModuleLoader* modules = nullptr;
    // 호스트 에셋 세션의 TypeRegistry·이름 pool이다(필수 — 셸 ShellAssets, Sandbox
    // EditorAssetSourceProject). 쿠커 설정 struct 타입이 들어가려면 그 세션의 타입 등록기가
    // modules에 붙어 있어야 한다. 설정 파일을 읽을 때만 쓴다. 쿠킹은 호스트가 소유하는 원천 전용
    // TypeRegistry(시작한 모듈의 타입 + scriptProgram의 Sparks 타입)로 한다(ScriptRuntime 54.6절
    // 11b-D1).
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    // 원천이 읽고 쓰는 파일 시스템이다(null이면 PhysicalFileSystem — 시험은 메모리 파일 시스템).
    platform::FileSystem* files = nullptr;
    // 호스트 에셋 세션의 배치·색인이다(필수). 엔진 전용 배치(Game 마운트 없음)는 InvalidArgument다
    // (STD216 — 호출자가 먼저 거른다).
    const ProjectLayout* layout = nullptr;
    AssetIndex* index = nullptr;
    // 설정 읽기의 Registry와 접근 문맥이다(필수 Registry — 호스트 패키지 집합의 것).
    ObjectRegistry* configRegistry = nullptr;
    ObjectAccessContext configAccess{};
    // 엔진 설정 디렉터리다. 비면 `<layout 엔진 디렉터리>/Config`이고 둘 다 없으면 InvalidArgument다
    // (시험은 메모리 파일 시스템 배치 루트 아래 절대 경로 "<root>/Engine/Config"). 프로젝트 설정
    // 디렉터리는 늘 layout.ConfigDirectory()다.
    StringView engineConfigDirectory{};
    // 처리기가 읽는 설정 문맥이다(필수 — 물리·navigation 설정). Sparks 프로그램도 이것으로
    // 링크한다.
    config::ConfigContext* settings = nullptr;
    // 원천이 쓸 Sparks 프로그램의 목록 파일이다(`Program.sparkprogram.json`의 경로, 비면 스크립트
    // 없음). 파일이 없어도 된다. 쿠킹 일을 넘길 때마다 다시 읽으므로 저장한 스크립트가 다음 쿠킹에
    // 바로 든다(ScriptRuntime 54.6절 11b-D3). 셸은 Editor 타깃 프로그램(SparksProgramFile)을 준다.
    StringView scriptProgram{};
    // 켜진 플러그인이다(scriptProgram을 주면 필수). 그 태그와 입력 액션 이름이 프로그램 링크에
    // 든다. 셸이 편집 World와 Tryout에 쓰는 목록과 같은 것을 준다.
    const ProjectPluginSet* plugins = nullptr;
    // 장치 backend 이름과 그 엔진 셰이더 형식(RenderBase EngineShaderFormat 값)이다(필수).
    StringView deviceBackend{};
    StringView deviceShaderFormat{};
    // 셰이더 타입 등록부다(null이면 머티리얼 구독자를 붙이지 않는다 — STD214). 구독자는 Tick
    // 안에서만 읽으므로 Start 때는 Freeze 전이어도 되고 첫 Tick 전에는 Freeze돼 있어야 한다.
    const shader::ShaderTypeRegistry* shaderTypes = nullptr;
    // 호스트 프로필 플랫폼 이름이다(빈 값이면 호스트 플랫폼 — ReadHostTargetProfile 인자).
    StringView platform{};
    EditorAssetSourceHookSetup typeHooks{};
    EditorAssetSourceProcessorSetup cookProcessors{};
    // 원천이 소유하는 메모리의 allocator다(null이면 원천 모듈 기본 — 시험의 실패 주입용,
    // EditorAssetSourceConfig::allocator).
    Allocator* sourceAllocator = nullptr;
    // 원천 준비 방식이다(EditorAssetSourceConfig::prepareMode로 넘긴다 — 기본 Thread, 시험은
    // 메모리 파일 시스템이라 Inline. Docs/Design/AssetSystem 22.4.2 9 AS5f3c).
    EditorPrepareMode prepareMode = EditorPrepareMode::Thread;
};

} // namespace rocks
