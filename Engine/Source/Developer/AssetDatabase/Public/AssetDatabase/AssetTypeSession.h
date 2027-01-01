#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>

namespace rocks {

class ModuleLoader;

// 에셋 세션(명령 하나 — Docs/Design/AssetSystem 7.1절 15 A2c3b, 에디터 실행 하나 — Docs/Design/
// RocksStrata 22장 STD42)이 시작하는 에셋 타입 모듈들이다(차례로 시작 — 각 의존 폐포의 타입이
// 등록된다, Docs/Design/AssetSystem 12.8절). 시험은 AssetTypeSession의 module 인자로 모듈 하나를
// 준다. AudioAssets는 사운드 에셋(Docs/Design/AudioSystem 3.36.1절 — World 없이 등록되도록
// EngineAudio에서 뗐다). 이 목록을 쓰는 호스트(기본 module)는 목록의 모든 모듈을 링크해야
// 한다(없으면 Start가 실패한다). CurveAssets는 커브 에셋이다(Docs/Design/CurveAssets 5.1절 — 커브
// 임포터 등록이 출력 타입을 찾으므로, 빠지면 asset-import가 임포터 등록 NotFound로 실패한다).
// CurveAtlas는 색 커브 atlas(Texture2D 파생 — CurveAssets 4장)다. 그 hook 등록은 타입을 보지
// 않으므로 빠지면 시작은 되지만 atlas 패키지 열기·asset-new가 모르는 타입으로 실패한다.
// LevelAssets·Prefab은 레벨·프리팹 패키지 타입이다(Docs/Design/RocksStrata 22장 ST8a2 — 다른 모듈의
// 의존 폐포에 없어, 빠지면 hook은 걸려도 레벨·프리팹 패키지 열기·복제가 모르는 타입으로 실패한다).
// Terrain은 칠 layer 정의 에셋(TerrainLayerInfo — Docs/Design/Terrain 2.6절)이다. 빠지면 layer info
// 패키지 열기·asset-new가 모르는 타입으로 실패한다. PlumeSchema는 효과 그래프 노드 속성 record와 그
// 의존 Plume의 효과 에셋(PlumeScript 등 — Docs/Design/Plume 6.12.13절)이다. 제품 임포터 묶음의
// 스크립트 원본 임포터 등록이 출력 타입을 찾으므로 빠지면 asset-import가 임포터 등록 NotFound로,
// Plume만 있으면 스크립트 원본 그래프 읽기가 등록 안 된 record로 실패한다(목록 호스트는
// ProductAssetHooks를 거쳐 링크한다). UiWidget은 Widget 에셋(WidgetAsset)과 Widget·slot
// 타입이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절 — 빠지면 Widget
// 패키지 열기· asset-new·asset-cook이 모르는 타입으로 실패한다). InputActions는 입력 액션·context
// 에셋, UiScreens는 입력 아이콘 자료(InputIconSet)와 화면 Widget, UiWorld는 게임 화면 Widget(동작
// 표시줄·동작 아이콘)이다(Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md "UG3c 구현
// 세부" 8항 UG3c4a — 빠지면 그 형식의 패키지 열기·asset-new·asset-cook이 모르는 타입으로 실패한다.
// 목록 호스트는 ProductAssetHooks를 거쳐 링크한다). SubtitleUi는 자막 화면의 컨트롤러
// (SubtitleWidget — Docs/Design/AudioSystem 3.59.4절)다. StaticLighting은 레벨 조명 자료
// (LevelLightingData — Docs/Design/Ignis 14.6.9절, 빠지면 그 패키지 열기·asset-cook이 모르는
// 타입으로 실패한다. 목록 호스트는 ProductAssetHooks → StaticLightingCook으로 링크한다)다.
// TerrainMaterial은 지형 머티리얼 노드의 속성 타입과 노드 등록이다(Docs/Design/Terrain 14.6.3절 —
// 빠지면 그 노드가 있는 머티리얼의 쿠킹·편집이 모르는 노드로 실패한다. 노드 등록은 모든 머티리얼의
// 쿠킹 키에 들어가므로 머티리얼을 쿠킹하는 호스트는 모두 이 목록으로 올려야 키가 같다).
// Abilities는 능력 정의와 능력 효과, 태그 효과 테이블, 능력 입력 표(AbilityDefinition·
// AbilityEffect·TagEffectTable·AbilityInputMap — Docs/Design/Abilities 6.1·3.1·5.7·6.7절)과
// 그 목록(AbilityKit — 같은 문서 11.2.1절),
// AbilityCues는 연출 에셋(AbilityCue — 같은 문서 8.4절),
// GameFeatures는 게임 기능 데이터(GameFeatureData — Docs/Design/ModularGameplay 6.1절)고
// AbilityFeatures는 그 안에 드는 능력 action(Docs/Design/Abilities 11.2.2절)이다.
// GameplayInteractions는 그 의존까지 더해 StateTree·행동 트리·Blackboard·EQS·Smart Object 정의
// 에셋이다. AnimationGraph는 애니메이션 그래프(Docs/Design/AnimationGraph 13.10절)다.
// PoseRetarget은 리타깃 에셋이고 그 의존인 IK rig까지 더한다(Docs/Design/PoseRetarget 6.5절).
// IkRigAnimation은 애니메이션 그래프의 IK Rig 노드다(Docs/Design/IkRig 5.2절).
// PoseRetargetAnimation은 Pose Retarget 노드다(Docs/Design/PoseRetarget 5.3절).
// ControlRigAnimation은 Control Rig 노드고 그 의존인 Control Rig 에셋까지
// 더한다(Docs/Design/ControlRig 11.7절). MotionWarping은 애니메이션 이벤트가 싣는 구간 설정이고
// MotionWarpingWorld는 프리팹과 레벨에 두는 컴포넌트다(Docs/Design/MotionWarping 2.1, 4.3절).
// AnimationBudget도 프리팹과 레벨에 두는 컴포넌트다(Docs/Design/AnimationBudget 3.2절).
// VirtualTextureTypes는 런타임 가상 텍스처(Docs/Design/VirtualTexture 5.1절)다.
// Font는 글꼴 에셋(FontFace·Font — Docs/Design/Font 4장), Hlod는 HLOD 층 에셋(HlodLayerAsset —
// Docs/Design/Hlod 2.1절)이다.
// TextureGraph는 텍스처를 만드는 그래프(Docs/Design/TextureGraph.ko.md 3장)다.
// 빠지면 그 형식의 패키지 열기·asset-new·asset-cook이 모르는 타입으로 실패한다(목록 호스트는
// ProductAssetHooks를 거쳐 링크한다).
inline constexpr StringView AssetTypeModules[] = {"Animation",
                                                  "Mesh",
                                                  "Texture",
                                                  "TextureGraph",
                                                  "AudioAssets",
                                                  "SoundGraph",
                                                  "CurveAssets",
                                                  "CurveAtlas",
                                                  "LevelAssets",
                                                  "Prefab",
                                                  "Terrain",
                                                  "PlumeSchema",
                                                  "UiWidget",
                                                  "InputActions",
                                                  "UiScreens",
                                                  "UiWebBrowser",
                                                  "UiWorld",
                                                  "SubtitleUi",
                                                  "StaticLighting",
                                                  "Abilities",
                                                  "AbilityCues",
                                                  "AbilityFeatures",
                                                  "GameFeatures",
                                                  "GameplayInteractions",
                                                  "AnimationGraph",
                                                  "TerrainMaterial",
                                                  "PoseRetarget",
                                                  "IkRigAnimation",
                                                  "PoseRetargetAnimation",
                                                  "ControlRigAnimation",
                                                  "MotionWarping",
                                                  "MotionWarpingWorld",
                                                  "AnimationBudget",
                                                  "VirtualTextureTypes",
                                                  "Font",
                                                  "Hlod"};

// 레벨에 놓는 타입을 가졌지만 에셋 타입 모듈(AssetTypeModules)만으로는 올라온다고 볼 수 없는
// 모듈이다(Docs/Design/Ignis 14.16.5절, Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
// PUD457). 레벨을 여는 호스트가 쓴다: 에셋 명령(AssetCommandlets StartLevelTypeModules)과 원천
// 호스트의 프로젝트 세션(EditorAssetSourceProject). 레벨에 놓는 Actor나 Component를 가진 모듈을
// 새로 만들면 여기와 두 모듈의 Build.cs 의존에 더한다. 빠지면 그 타입이 있는 레벨이 읽기 전용으로
// 열려, 레벨을 여는 명령이 거절하고 원천 호스트는 레벨을 저장하지 못한다.
inline constexpr StringView LevelTypeModules[] = {"Ai", "EnginePlume", "ScriptWorld",
                                                  "WorldStreaming"};

// 에셋 타입 등록 세션이다(ModuleLoader 3.11절): 에셋 타입 모듈(AssetTypeModules — AssetRuntime은 그
// 의존)을 시작하고 이 TypeRegistry의 타입 등록기를 붙인다. Name pool도 둔다. 소멸이 등록기를 떼고
// Registry·pool을 닫는다. 에셋 명령(AssetCommandlets)과 에디터 셸(EditorFramework)이 쓴다.
//
// 사용 예:
//   AssetTypeSession types(allocator, modules);
//   if (auto started = types.Start(); !started) { report types.Module(); }
//   config.packages.types = &types.Types();
//   config.packages.registryOptions.names = &types.Names();
class ROCKS_ASSETDATABASE_API AssetTypeSession {
public:
    // module은 시작할 에셋 타입 모듈이다(비면 AssetTypeModules 전부 — 복사하지 않으므로 그 문자열도
    // 이 객체보다 오래 산다). modules는 이 객체보다 오래 산다. sharedNames(선택)는 바깥 이름
    // pool이다(Docs/Design/RocksStrata 40.12절 SN1a — 에디터 셸은 호스트 설정 pool을 준다).
    // 빌림이고 이 객체보다 오래 살며 이미 Initialize된 pool이어야 한다(닫지 않는다). 없으면 Start가
    // 자기 pool을 연다.
    AssetTypeSession(Allocator& allocator, ModuleLoader& modules, StringView module = {},
                     NamePool* sharedNames = nullptr) noexcept;
    ~AssetTypeSession() noexcept;
    AssetTypeSession(const AssetTypeSession&) = delete;
    AssetTypeSession& operator=(const AssetTypeSession&) = delete;

    // Start 전에 부른다: 에셋 타입 모듈 다음, 타입 등록기를 붙이기 전에 시작할 모듈 이름이다
    // (프로젝트가 켠 플러그인의 링크된 모듈 — ProjectPluginModules::Linked, Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 b). 이름은 복사하지 않으므로 그 문자열과
    // 배열이 이 객체보다 오래 산다. 다시 부르면 바꾼다.
    //
    // 사용 예: types.SetExtraModules(plugins.Linked()); (void)types.Start();
    void SetExtraModules(Span<const StringView> names) noexcept {
        extraModules_ = names;
    }

    // 모듈(에셋 타입 모듈, 그다음 SetExtraModules 목록)을 시작하고 등록기를 붙인 뒤 pool을 연다.
    // 실패하면 오류(모듈 시작 실패는 그 report의 오류 — 없으면 Unsupported)이고 Module()이 실패한
    // 모듈이다.
    Result<void> Start() noexcept;

    TypeRegistry& Types() noexcept {
        return types_;
    }

    NamePool& Names() noexcept {
        return sharedNames_ != nullptr ? *sharedNames_ : names_;
    }

    // 시작하는 에셋 타입 모듈 이름이다(실패 줄이 쓴다 — 목록이면 Start가 실패한 모듈, 시작 전이나
    // 성공 뒤에는 첫 모듈).
    StringView Module() const noexcept {
        return module_;
    }

private:
    ModuleLoader* modules_;
    StringView module_;
    // module이 비어 AssetTypeModules 전부를 시작하는지다.
    bool defaultModules_ = false;
    // 타입 모듈 다음에 시작할 모듈이다(빌림 — SetExtraModules).
    Span<const StringView> extraModules_{};
    TypeRegistry types_;
    ModuleTypeRegistrations registrations_;
    NamePool names_;
    // 바깥 pool이다(있으면 names_는 열지 않는다).
    NamePool* sharedNames_ = nullptr;
    bool attached_ = false;
    bool namesReady_ = false;
};

} // namespace rocks
