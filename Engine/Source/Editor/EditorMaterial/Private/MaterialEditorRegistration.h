#pragma once

#include "GraphTools/MaterialNodeReveal.h"
#include "Instances/MaterialInstanceRegistration.h"
#include "MaterialEditorCatalog.h"
#include "MaterialNodeFavorites.h"
#include "PlatformStats/MaterialPlatformChoice.h"
#include "PlatformStats/MaterialPlatforms.h"
#include "Preview/MaterialEditorPreferences.h"
#include "Preview/MaterialSettingsOpener.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::render {
class EngineShaderHost;
} // namespace rocks::render

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class EditorViewportModuleApi;
class GraphEditing;
class MaterialEditorWindow;
class MaterialHierarchyMenu;
class MaterialBakery;
class MaterialNodePreviewBundles;
class MenuFillContext;
class ShellExtensions;
class ShellHostProfile;
struct PanelSelfCheckContext;

// 머티리얼 편집기 모듈의 셸 등록이다(Docs/Design/MaterialEditor 5.8절 ME1c1·ME1c2): 명령 셋
// Strata.MaterialEditor(Home·연결선 Curve·Line — 부모 GraphEditor 셋), 편집기 툴바 묶음
// MaterialTools·Graph와 연결선 하위 메뉴, Material 종류(셸 테이블에서 옮겨 온 표시 이름·아이콘·색·
// 분류 — open 비움, create는 새 머티리얼 — 5.8절 ME1d), 에셋 편집기 MaterialEditor(독 영역
// Viewport·Details·Graph — MaterialEditorWindow), 저장 전 hook(참조 맞춤 SyncMaterialReferences)을
// 올리고 놓는다. 그래프 결합의 노드 종류 등록부는 편집기 전용 MaterialCookCatalog다(첫 창을 열 때
// 에셋 Registry의 Name pool로 만든다 — 쿠킹·소스 구독자 catalog와 따로, 5.9절). catalog 소멸은
// pool에 손대지 않는다(이름 lease를 쥐지 않는다 — 셸이 끝난 뒤 Shutdown에서 부서져도 된다). 소유
// 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .commands = shell->Commands(), .menus = shell->Menus()},
//                               context.Lease());
//   registration.Release();
class MaterialEditorRegistration final {
public:
    // 셸 재료다(Release까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        // 새 머티리얼 만들기 실패 알림이다(null이면 로그만 — 시험).
        EditorNotifications* notifications = nullptr;
        // 미리보기 조명을 저장할 모듈이다(없으면 그 창에만 남는다).
        EditorViewportModuleApi* viewports = nullptr;
        // 셰이더 호스트다. 실행 중 컴파일하는 공급자가 붙어 있어야 노드에 그림이 보인다.
        const render::EngineShaderHost* shaders = nullptr;
        // 머티리얼 편집기 설정 화면을 여는 함수다(Release까지 산다. 없으면 그 메뉴 항목이 없다).
        const MaterialSettingsOpener* openSettings = nullptr;
    };

    explicit MaterialEditorRegistration(Allocator& allocator) noexcept;
    ~MaterialEditorRegistration() noexcept;

    MaterialEditorRegistration(const MaterialEditorRegistration&) = delete;
    MaterialEditorRegistration& operator=(const MaterialEditorRegistration&) = delete;

    // 명령 셋·툴바·종류·편집기·저장 전 hook을 올린다. 오류: 두 번 AlreadyExists, 각 등록의
    // 오류(올린 것은 놓는다 — 셸 테이블에 Material 줄이 남아 있으면 종류 등록이 AlreadyExists).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;

    // 편집기(host가 그 창 내용을 놓는다)·hook·종류 등록을 놓고, 셸 그래프 편집 기반이 살아 있으면
    // 편집기 등록부의 그래프 세션을 닫은 뒤 catalog를 부순다(5.8절 ME1c 세부 8 — 닫지 못하면 Error
    // 뒤 catalog를 남긴다). 올리지 않았으면 아무것도 하지 않는다.
    void Release() noexcept;

    bool IsRegistered() const noexcept {
        return extensions_ != nullptr;
    }

    // 셸의 그래프 편집 기반이다. 셸에 에셋 편집이 없거나 등록 전이면 null이다.
    GraphEditing* Graphs() const noexcept;
    // 편집기 창과 같은 노드 종류 등록부다. 없으면 만든다. 노드 등록이 바뀌면 다른 등록부로 바뀔 수
    // 있으니(MaterialEditorCatalog) 쥐어 두지 않고 쓸 때마다 부른다. 오류: 셸 에셋 세션이 없음
    // NotReady, catalog를 만드는 오류.
    Result<nodegraph::NodeTypeRegistry*> NodeTypes() noexcept;

    // EditorMaterialModuleApi::MakeBakery다.
    Result<SharedPtr<MaterialBakery>> MakeBakery(const AssetEditorArgs& args) noexcept;

    // 편집기 노드 catalog다(첫 창을 열기 전이거나 노드 등록이 바뀌어 놓았으면 null — 시험).
    const MaterialCookCatalog* Catalog() const noexcept {
        return catalog_.Get();
    }

    // 저장 전 hook 몸체다: 의존 패키지를 여는 쪽으로 머티리얼 참조를 그래프에 맞춘다(5.4절 — 연
    // 패키지는 열어 둔다).
    static Result<void> SyncReferences(const AssetPreSaveArgs& args) noexcept;

private:
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    // asset을 고치는 창에서 node를 보인다(MaterialNodeReveal).
    bool RevealNode(AssetId asset, Guid node) noexcept;
    // Material 종류의 만드는 함수다(5.8절 ME1d 세부 2 — MED13): 셸 에셋 세션의 CreateAsset에
    // 결과 노드 하나짜리 그래프 init(FillNewMaterial)을 준다. 편집기는 열지 않는다(UE). 실패는
    // Error 로그와 셸 알림이다. 오류: 셸 에셋 세션이 걸리지 않음 NotReady, 편집기 catalog·
    // CreateAsset의 오류.
    Result<AssetId> Create(const AssetCreateArgs& args) noexcept;
    // MaterialFunction 종류와 그 만드는 방법 셋(함수·레이어·혼합 — 15.6절 11)을 올린다.
    // 편집기는 머티리얼의 것을 함께 쓴다. 실패하면 올린 것을 놓는다.
    Result<void> RegisterFunctions(const Shell& shell, const ModuleLease& lease) noexcept;
    void ReleaseFunctions() noexcept;
    // usage의 새 함수를 만든다. 오류는 Create와 같다.
    Result<AssetId> CreateFunction(const AssetCreateArgs& args,
                                   material::MaterialFunctionUsage usage) noexcept;
    // 셸 에셋 세션으로 새 에셋을 만들고 init으로 채운다(편집기 catalog를 먼저 만든다).
    Result<AssetId> CreateWith(const AssetCreateArgs& args,
                               const AssetCreateInitializer& init) noexcept;
    // 문맥의 창이 함수를 고치는지다. 함수 창에는 Hierarchy와 Platform Stats가 없다(15.6절 2).
    bool IsFunctionWindow(const MenuFillContext& context) const noexcept;
    // 만들기 실패 알림을 띄운다(알림 서비스가 없으면 아무것도 하지 않는다 — 로그는 부르는 쪽).
    void NotifyCreateFailed(ErrorCode error) noexcept;
    // self-test 내용 검사다(content가 이 등록이 만든 창 내용이면 그 창 검사 — 아니면 Error와 거짓).
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // 명령 셋을 정의하고 셸에 올린다(ME1c2 세부 2 — 부모 GraphEditor 셋, 노드 키 셋은 부모 없음).
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    // 셸 프레임마다 열린 창을 갱신한다(Docs/Design/MaterialEditor 11.2절 MES2).
    void Tick() noexcept;
    bool NeedsFrames() const noexcept;
    // 창의 번역 대상이다.
    struct Targets {
        // 진단이 쓴다(호스트 프로필의 첫 형식 — 11.2절 MES1).
        Optional<material::MaterialTranslationTarget> material{};
        // 노드 그림이 쓴다. 지금 그리는 렌더러의 형식이다(12.5b절 MED44).
        Optional<material::MaterialTranslationTarget> nodes{};
        String nodeFormatId;
        // Platform Stats가 견주는 형식이다(14.6절).
        SharedPtr<const MaterialPlatforms> platforms{};
    };

    // 읽지 못한 대상은 비었다(까닭은 로그).
    void ReadTargets(ShellHostProfile* host, Targets& out) noexcept;
    // 노드 그림의 셰이더를 맡길 곳이다. 첫 창에서 만든다. 실행 중 컴파일할 수 없으면 null이다.
    MaterialNodePreviewBundles* EnsurePreviewBundles() noexcept;
    // 아직 놓지 않은 굽는 것이 있는가다.
    bool AnyBakery() const noexcept;
    // 새로 필요한 노드 그림의 셰이더를 컴파일하게 한다.
    void PublishPreviewBundles() noexcept;
    // 셋 등록을 놓고 부모를 끊는다(Release·등록 실패 되감기 — 셋 정의는 남는다).
    void ReleaseCommands() noexcept;
    // 편집기 툴바 묶음 둘과 연결선 하위 메뉴를 더한다(ME1c2 세부 7).
    Result<void> RegisterToolBar(const Shell& shell, const ModuleLease& lease) noexcept;
    // 미리보기 툴바(AssetEditor.PreviewToolbar)의 View 묶음 앞에 도형 묶음을 더한다(6.3절 6).
    Result<void> RegisterPreviewToolBar(const Shell& shell, const MenuOwnerToken& owner) noexcept;
    // 문맥의 viewport가 이 등록이 만든 창의 것이면 도형 콤보를 채운다(다른 편집기면 빈 묶음).
    Result<void> FillPreviewToolBar(ui::ToolBarBuilder& bar,
                                    const MenuFillContext& context) noexcept;
    // 만든 창 내용이나 굽는 것이 하나라도 살아 있는가다(catalog를 바꿀 수 있는지 —
    // MaterialEditorCatalogUsers).
    static bool AnyWindow(void* context) noexcept;
    // 셸 그래프 편집 기반이 살아 있으면 registry의 그래프 세션을 닫는다. 셸이 끝났으면 세션은 이미
    // 없다(5.8절 ME1c 세부 8).
    static Result<usize> CloseSessions(void* context,
                                       const nodegraph::NodeTypeRegistry& registry) noexcept;

    Allocator& allocator_;
    // Register가 받은 셸 재료다(Release까지).
    ShellExtensions* extensions_ = nullptr;
    EditorCommands* commands_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    EditorViewportModuleApi* viewports_ = nullptr;
    const render::EngineShaderHost* shaders_ = nullptr;
    const MaterialSettingsOpener* openSettings_ = nullptr;
    // 창들이 다른 창의 노드로 갈 때 쓴다.
    MaterialNodeReveal reveal_;
    // 창들이 나눠 쓴다(등록 토큰보다 먼저 선언해 창보다 오래 산다).
    UniquePtr<MaterialNodePreviewBundles> previewBundles_;
    // 미리보기 사용자 설정이다(창들이 나눠 쓴다 — 등록 토큰보다 먼저 선언해 창보다 오래 산다).
    MaterialEditorPreferences preferences_;
    // 즐겨 찾는 노드다(수명은 preferences_와 같다).
    MaterialNodeFavorites favorites_;
    // Platform Stats에서 고른 형식과 품질이다(수명은 preferences_와 같다).
    MaterialPlatformChoice platformChoice_;
    // 명령 셋 정의다(첫 Register가 만든다 — 다시 시작하면 같은 정의를 올린다, ME1c2 세부 2). 열린
    // 창 명령 목록이 공유 소유로 쥔다(목록은 셋을 참조로 쥐고, host 메뉴 문맥이 창이 닫힐 때까지
    // 목록을 쥔다 — 이 등록이 먼저 부서져도 셋은 남는다).
    SharedPtr<ui::CommandSet> commandSet_;
    // 키로 노드를 만드는 셋이다(9.2절 MEN4 — 수명은 commandSet_과 같다).
    SharedPtr<ui::CommandSet> nodeCommandSet_;
    // 만든 창 내용이다(self-test 검사가 창 내용으로 찾고, catalog가 열린 창이 있는지 묻는다 — 놓인
    // 창은 다음 Make가 치운다). catalog_보다 먼저 선언한다(catalog_의 알림이 읽는다).
    Array<WeakPtr<MaterialEditorWindow>> windows_;
    // 다른 편집기에 준 것이다. catalog와 previewBundles_를 쓴다.
    Array<WeakPtr<MaterialBakery>> bakeries_;
    // 편집기 catalog와 그래프 색 테이블이다. 등록 토큰보다 먼저 선언된다(토큰을 먼저 놓아 창 내용이
    // catalog를 놓은 뒤 부서진다).
    MaterialEditorCatalog catalog_;
    // 인스턴스 창이다. preferences_와 catalog_를 쓴다.
    MaterialInstanceRegistration instances_;
    // Hierarchy 콤보다. 메뉴의 채우기가 가리키므로 menuOwner_보다 오래 산다.
    UniquePtr<MaterialHierarchyMenu> hierarchy_;
    AssetKindToken kind_;
    AssetKindToken functionKind_;
    AssetKindToken layerCreation_;
    AssetKindToken layerBlendCreation_;
    ShellExtensionToken editor_;
    ShellExtensionToken preSave_;
    ShellExtensionToken thumbnail_;
    ShellExtensionToken frame_;
    CommandSetToken commandsToken_;
    CommandSetToken nodeCommandsToken_;
    MenuOwnerToken menuOwner_;
};

} // namespace rocks::editor
