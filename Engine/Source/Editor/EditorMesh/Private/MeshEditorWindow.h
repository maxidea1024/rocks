#pragma once

#include "Extensions/MeshEditCloseQuestion.h"
#include "Extensions/MeshEditorExtensions.h"
#include "MeshSettingsServices.h"
#include "Preview/MeshPreviewState.h"
#include "Viewport/MeshMaterialViews.h"

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class MeshFileReaderRegistry;
} // namespace rocks

namespace rocks::ui {
class CommandList;
class CommandSet;
class DockManager;
class Element;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

class InspectorView;
class AssetWindowReimport;
class ClothingTab;
class CollisionWorker;
class ClothPaintViewportTool;
class EditDocument;
class EditorCommands;
class MeshCollisionTools;
class MeshSocketTools;
class MeshDetailsLayout;
class MeshLodImport;
class MeshMorphTools;
class EditorViewportModuleApi;
class MeshPreview;
class MeshSectionBounds;
class MeshSectionMenu;
class MeshSkeletonTools;
class MaterialParameterEditor;
class MeshEditorExtensionRegistry;
class MeshCurveTools;
class NameFindTab;
class PreviewSceneTab;
class RelatedAssetBar;
class RelatedAssetHistory;
class SkeletalContentImport;
class ShellExtensions;
class SkeletalMeshViewTool;
class StaticMeshUvRemoval;
class StaticMeshViewTool;
struct PanelSelfCheckContext;
struct PreviewStaticMesh;

// 메시 편집기 창의 종류다(Docs/Design/MeshEditor 6.7절 — 탭 id·글·기본 배치가 갈린다).
enum class MeshEditorKind : uint8 {
    Static,
    Skeletal,
};

// 메시 편집기 창 하나를 지을 재료다. editor는 host의 공장 인자, extensions는 세부
// 공장(Inspector)이다. 포인터 재료는 창 내용의 release까지 산다.
struct MeshEditorWindowArgs {
    MeshEditorKind kind = MeshEditorKind::Static;
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    // LOD로 읽을 수 있는 메시 파일 형식이다. null이면 LOD Import가 꺼진다.
    const MeshFileReaderRegistry* readers = nullptr;
    // 셸 명령이다. null이면 Clothing 탭 목록의 F2·Delete 키가 없다.
    const EditorCommands* commands = nullptr;
    // Preview Scene Settings 탭을 만든다. null이면 그 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    // 머티리얼의 파라미터를 고친다. null이면 Find/Replace가 머티리얼을 고치지 못한다.
    MaterialParameterEditor* materialParameters = nullptr;
    // 사용자 설정을 고치는 모듈이다. 비면 칠하기 설정 자리에 안내 글이 있고 스켈레톤 보기 옵션이
    // 꺼진다.
    MeshSettingsServices settingsServices{};
    // 스킨 메시 편집기의 명령 셋이다(천 칠하기 단축키가 찾는다). 비면 그 단축키가 없다.
    SharedPtr<ui::CommandSet> commandSet{};
    // 정적 메시의 볼록 나누기가 도는 worker다. null이면 충돌 도구가 없다.
    CollisionWorker* collisionWorker = nullptr;
    // 연 에셋의 기록이다. null이면 관련 에셋 줄이 없다.
    RelatedAssetHistory* relatedAssets = nullptr;
    // 스킨 메시 창에 붙일 확장이다(Docs/Design/MeshModeling 4.1절). null이면 붙이지 않는다.
    const MeshEditorExtensionRegistry* meshExtensions = nullptr;
};

// 메시 편집기 창 내용이다(Docs/Design/MeshEditor 6.7절 MX1 — UE FStaticMeshEditor·
// FSkeletalMeshEditor의 탭 셋 가운데 이 단계 몫). 독 영역 하나에 Viewport(미리보기
// MeshPreview)와 세부 탭(정적 Details·스킨 Asset Details — Inspector 세부
// 공장, 메시 객체)을 등록하고 UE 기본 배치로 연다(정적: 오른쪽 기둥 0.25 / 0.95, 스킨: 오른쪽 0.2,
// Viewport 탭 줄 숨김). 스킨 메시는 세부 탭 뒤에 Preview Scene Settings가 있고, 정적 메시는 Window
// 메뉴로 연다(13.7절). Release는 세부 내용과 미리보기 장면을 놓는다(그 뒤 문서·명령·객체를 쓰지
// 않는다 — AssetEditorContent 계약). 세부에는 Details 상태 MeshDetailsLayout을 인스턴스 배치로
// 건다(8.2절 — 메시 타입). 소유 스레드 전용이다.
//
// 수명: 독 영역·탭 내용은 창이 쥔다(탭 생성기가 내용 SharedPtr과 세부 내용의 lease를 쥔다 — 창이
// 부서질 때까지 Inspector 코드를 보존한다). 이 객체는 host가 쥔 release가 쥐고 release 뒤 부서진다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<MeshEditorWindow>::TryMake(allocator, allocator);
//   if (window && window.Value()->Build({.kind = MeshEditorKind::Static, .editor = &args,
//                                        .extensions = extensions})) { /* Docks()를 내용으로 */ }
class MeshEditorWindow final {
public:
    explicit MeshEditorWindow(Allocator& allocator) noexcept;
    ~MeshEditorWindow() noexcept;

    MeshEditorWindow(const MeshEditorWindow&) = delete;
    MeshEditorWindow& operator=(const MeshEditorWindow&) = delete;

    // 탭 셋을 짓는다. 오류: 재료(editor·extensions·문서·편집 명령·대표 객체·셰이퍼)가 모자람
    // InvalidArgument, 세부 공장·글·독 영역의 오류(지은 세부 내용은 놓는다).
    Result<void> Build(const MeshEditorWindowArgs& args) noexcept;

    // 세부 내용과 미리보기 장면을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // 닫기 전에 물을 적용하지 않은 값이 있는지다(Release 뒤에는 거짓 — RocksStrata 33.15절).
    bool HasUnapplied() const noexcept;
    // 적용하지 않은 값을 이 창 위에 묻는다. LOD 설정이 먼저이고(MeshDetailsLayout::AskBeforeClose),
    // 그만두지 않았으면 확장의 것을 묻는다(MeshEditCloseQuestion). Release 뒤에는 NotReady다.
    Result<void> AskBeforeClose(AssetEditorCloseReply&& reply) noexcept;

    // 창의 Save 앞과 뒤를 확장에 알린다. Prepare가 오류면 저장하지 않는다.
    Result<void> PrepareSave() noexcept;
    void FinishSave() noexcept;

    // 창에 붙은 확장이다(정적 메시이거나 Release 뒤에는 비어 있다).
    MeshEditorExtensions& Extensions() noexcept {
        return extensions_;
    }

    // 등록을 놓은 확장을 창에서 뺀다.
    void RemoveExtension(uint64 handle) noexcept;

    // 확장의 닫기 물음이다(확장이 없거나 Release 뒤에는 null — 시험).
    MeshEditCloseQuestion* CloseQuestion() const noexcept {
        return closeQuestion_.Get();
    }

    // 이 에셋의 재임포트다(host가 주지 않았거나 Release 뒤에는 null).
    AssetWindowReimport* Reimport() const noexcept {
        return released_ ? nullptr : reimport_;
    }

    // LOD 임포트다(Build 전·Release 뒤에는 null).
    MeshLodImport* LodImport() const noexcept {
        return released_ ? nullptr : lodImport_.Get();
    }

    // 형상이나 스킨 가중치만 읽는 임포트다(정적 메시이거나 Build 전·Release 뒤에는 null).
    SkeletalContentImport* ContentImport() const noexcept {
        return released_ ? nullptr : contentImport_.Get();
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    MeshEditorKind Kind() const noexcept {
        return kind_;
    }

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    // Clothing 탭이다(정적 메시이거나 Build 전·Release 뒤에는 null).
    ClothingTab* Clothing() const noexcept {
        return released_ ? nullptr : clothing_.Get();
    }

    // 천 칠하기가 켜져 있는지다(Clothing 탭을 닫으면 꺼진 것이다 — 14.6절 1).
    bool IsClothPaintActive() const noexcept;
    // 천을 칠하는 viewport 도구다(정적 메시이거나 Build 전·Release 뒤에는 null — 시험·self-test).
    ClothPaintViewportTool* PaintTool() const noexcept {
        return paintTool_.Get();
    }

    // 천 칠하기를 켜고 끈다. 켜면 Clothing 탭을 열고 앞으로 가져온다. 탭을 열지 못하면 Warning을
    // 남기고 켜지 않는다. 정적 메시이거나 Release 뒤에는 아무것도 하지 않는다.
    void SetClothPaintActive(bool active) noexcept;

    // Preview Scene Settings 탭이다(뷰포트 모듈이 없거나 Build 전·Release 뒤에는 null).
    PreviewSceneTab* PreviewScene() const noexcept {
        return released_ ? nullptr : previewScene_.Get();
    }

    // 충돌 도구다(스킨 메시이거나 worker가 없거나 Build 전·Release 뒤에는 null).
    MeshCollisionTools* Collision() const noexcept {
        return released_ ? nullptr : collision_.Get();
    }

    // 소켓 도구다(스킨 메시이거나 Build 전·Release 뒤에는 null).
    MeshSocketTools* Sockets() const noexcept {
        return released_ ? nullptr : sockets_.Get();
    }

    // 스켈레톤 도구다(정적 메시이거나 Build 전·Release 뒤에는 null).
    MeshSkeletonTools* Skeleton() const noexcept {
        return skeleton_.Get();
    }

    // morph target 도구다(정적 메시이거나 Build 전·Release 뒤에는 null).
    MeshMorphTools* Morphs() const noexcept {
        return morphs_.Get();
    }

    // 커브 정보 도구다(정적 메시이거나 Build 전·Release 뒤에는 null).
    MeshCurveTools* Curves() const noexcept {
        return curves_.Get();
    }

    // Find/Replace 탭이다(정적 메시이거나 에셋 세션이 없거나 Build 전·Release 뒤에는 null).
    NameFindTab* NameFind() const noexcept {
        return nameFind_.Get();
    }

    // Find/Replace 탭을 앞에 열고 curve를 쓰는 곳을 찾는다. None이면 커브를 찾는 화면만 연다. 탭이
    // 없으면 아무것도 하지 않는다.
    void FindCurveUses(Name curve) noexcept;

    // 툴바 오른쪽 끝에 놓는 관련 에셋 줄이다(정적 메시이거나 기록이 없거나 Build 전·Release 뒤에는
    // null).
    const SharedPtr<RelatedAssetBar>& RelatedAssets() const noexcept {
        return relatedAssets_;
    }

    // 정적 메시 viewport의 그리기와 고르기다(스킨 메시이거나 Build 전·Release 뒤에는 null).
    StaticMeshViewTool* ViewTool() const noexcept {
        return viewTool_.Get();
    }

    // 스킨 메시 viewport의 본 그리기와 고르기다(정적 메시이거나 Build 전·Release 뒤에는 null).
    SkeletalMeshViewTool* SkeletalViewTool() const noexcept {
        return skeletalViewTool_.Get();
    }

    // 보고 있는 UV 채널을 지우는 동작이다(스킨 메시이거나 Build 전·Release 뒤에는 null).
    const SharedPtr<StaticMeshUvRemoval>& UvRemoval() const noexcept {
        return uvRemoval_;
    }

    // viewport의 Show 메뉴에 commands의 보기 명령을 넣는다. self는 이 창이다. 목록은 Release까지
    // 쥔다.
    void SetViewCommands(const WeakPtr<MeshEditorWindow>& self,
                         const SharedPtr<ui::CommandList>& commands) noexcept;

    // Details 상태다(Build 전·Release 뒤에는 null — 시험·self-test).
    MeshDetailsLayout* DetailsLayout() const noexcept {
        return layout_.Get();
    }

    // 세부 탭 내용이다(Inspector 세부 — 시험·self-test).
    const SharedPtr<ui::Element>& Details() const noexcept {
        return details_.element;
    }

    // 미리보기 값이다(고른 LOD — Details·viewport 툴바·미리보기 장면이 함께 본다). 창과 함께 산다.
    MeshPreviewState& PreviewState() noexcept {
        return previewState_;
    }

    // 미리보기다(Build 전에는 null — 시험·self-test).
    const MeshPreview* Preview() const noexcept {
        return preview_.Get();
    }

    // Viewport 탭 내용이다(미리보기 viewport — 툴바 문맥에서 창을 찾을 때와 시험·self-test).
    const SharedPtr<ui::Element>& Viewport() const noexcept {
        return viewport_;
    }

    // 셸 self-test 내용 검사다(6.8절): 탭 둘이 열려 있고, Viewport 탭 줄이 숨겨져 있고, 탭 내용이
    // 세부 요소·viewport인지 본다. 버려도 되는 프로젝트면(context.scratchProject) 정적 메시에
    // 빌드 설정을 하나 모은 채로 두고(빌드 묶음 캡처와 셸의 닫기 물음 검사가 쓴다), 스킨 메시는
    // Clothing 탭을 본 뒤(CheckClothingTab — 천 둘이 남는다) 형상을 따로 읽은 것으로 적는다(원본
    // 셋을 보이는 재임포트 펼침 캡처). 아니고 context가
    // 프레임·캡처 함수를 주면 미리보기 그림과 LOD 메뉴를 본다. 실패는 항목마다 Error 로그와
    // 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    // 미리보기가 새 쿠킹 결과를 그리기 시작했다. LOD의 크기를 Details에 준다.
    void OnStaticMeshShown(const PreviewStaticMesh& mesh) noexcept;
    // 머티리얼을 바꾸는 보기와 그동안의 조명·배경을 보기 값에 맞춘다(21.3절).
    void UpdateMaterialViews() noexcept;
    // 그리는 쿠킹 결과가 지금 문서의 것인지 답하는 함수다. 에셋 문서가 아니면 비어 있다.
    static Delegate<bool()> MakeBuiltLodsCurrent(const AssetEditorArgs& editor) noexcept;
    // Viewport 탭 내용인 미리보기를 만든다.
    Result<void> BuildViewport(const MeshEditorWindowArgs& args) noexcept;
    // 펼친 LOD Import 콤보와, 만든 glTF를 LOD 1로 임포트한 창을 캡처한다(10.14절 8 — LOD 0 뒤).
    bool SelfCheckLodImport(const PanelSelfCheckContext& context) noexcept;
    // 미리보기 그림과, 펼친 LOD 메뉴를 캡처한다(엔진 메시나 임포트한 메시 창).
    bool SelfCheckPreview(const PanelSelfCheckContext& context) noexcept;
    // Preview Scene Settings 탭을 앞에 두고 캡처한 뒤 세부 탭으로 돌아온다.
    bool SelfCheckPreviewScene(const PanelSelfCheckContext& context) noexcept;
    // 원본 LOD를 하나 넣고 LOD를 하나 더 임포트한 뒤, LOD 0의 빌드 묶음을 펼쳐 캡처한 뒤 설정
    // 하나를 모은다.
    bool SelfCheckBuildSettings(const PanelSelfCheckContext& context) noexcept;
    // 축소 묶음과 Polyte Settings 범주를 찍는다. 모은 Polyte 설정은 되돌린다.
    bool SelfCheckStagedSettings(const PanelSelfCheckContext& context,
                                 InspectorView& view) noexcept;
    // 스킨 메시 LOD 1의 축소 묶음과 LOD 단추 행을 찍고, 모으기와 되돌리기를 본다(LOD 1이 있어야
    // 한다).
    bool SelfCheckSkeletalLods(const PanelSelfCheckContext& context) noexcept;
    // 형상을 따로 읽은 것으로 적는다(그 뒤 재임포트 펼침은 원본 셋을 보인다 — 11.4절 3).
    bool SelfCheckContentSources() noexcept;
    // 스킨 메시의 내용 임포트를 만든다.
    Result<void> StartContentImport(const MeshEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks(const MeshEditorWindowArgs& args) noexcept;
    // 스킨 메시의 Clothing 탭을 등록한다(열지는 않는다).
    Result<void> RegisterClothing(const MeshEditorWindowArgs& args, ui::DockManager& area) noexcept;
    // 스킨 메시의 커브 도구를 만들고 Anim Curves 탭을 등록한다(스켈레톤 도구 앞, 열지는 않는다).
    Result<void> RegisterCurves(const MeshEditorWindowArgs& args, ui::DockManager& area) noexcept;
    Result<void> RegisterNameFind(const MeshEditorWindowArgs& args, ui::DockManager& area) noexcept;
    // 스킨 메시의 스켈레톤 도구를 만들고 Skeleton Tree 탭을 등록한다(열지는 않는다).
    Result<void> RegisterSkeleton(const MeshEditorWindowArgs& args, ui::DockManager& area) noexcept;
    // 스킨 메시의 morph target 도구를 만들고 Morph Target Previewer 탭을 등록한다(열지는 않는다).
    Result<void> RegisterMorphTargets(const MeshEditorWindowArgs& args,
                                      ui::DockManager& area) noexcept;
    // 스킨 메시의 섹션 메뉴를 미리보기에 잇는다.
    Result<void> StartSectionMenu(const MeshEditorWindowArgs& args) noexcept;
    // 천 칠하기 도구를 만든다(탭 등록 뒤).
    Result<void> StartClothPaint(const MeshEditorWindowArgs& args) noexcept;
    // 스킨 메시의 보기 도구를 미리보기 viewport에 얹는다(칠하기 도구 뒤).
    Result<void> StartSkeletalView(const MeshEditorWindowArgs& args) noexcept;
    // 등록된 확장을 만들어 붙인다(보기 도구 뒤). 만들지 못한 확장은 Warning을 남기고 건너뛴다.
    Result<void> StartExtensions(const MeshEditorWindowArgs& args) noexcept;
    // 정적 메시의 보기 도구를 미리보기 viewport에 얹는다(소켓·충돌 도구 뒤).
    Result<void> StartStaticView(const MeshEditorWindowArgs& args) noexcept;
    // Preview Scene Settings 탭을 등록한다(열지는 않는다).
    Result<void> RegisterPreviewScene(const MeshEditorWindowArgs& args,
                                      ui::DockManager& area) noexcept;
    // 정적 메시의 충돌 도구를 만들고 Convex Decomposition 탭을 등록한다(열지는 않는다).
    Result<void> RegisterCollision(const MeshEditorWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    // 정적 메시의 소켓 도구를 만들고 Socket Manager 탭을 등록한다(충돌 도구 뒤, 열지는 않는다).
    Result<void> RegisterSockets(const MeshEditorWindowArgs& args, ui::DockManager& area) noexcept;

    Allocator& allocator_;
    MeshEditorKind kind_ = MeshEditorKind::Static;
    AssetWindowReimport* reimport_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    EditDocument* document_ = nullptr;
    ObjectHandle mesh_{};
    // Details 상태와 미리보기가 빌리므로 그보다 오래 산다.
    MeshPreviewState previewState_;
    // 창의 부품이 모두 빌린다. Release가 맨 먼저 비운다.
    MeshEditorExtensions extensions_;
    SharedPtr<MeshEditCloseQuestion> closeQuestion_;
    SharedPtr<MeshLodImport> lodImport_;
    SharedPtr<SkeletalContentImport> contentImport_;
    // 탭 생성기도 쥔다. 내용은 탭을 처음 열 때 만든다.
    SharedPtr<ClothingTab> clothing_;
    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<MeshCollisionTools> collision_;
    SharedPtr<MeshSocketTools> sockets_;
    // Details 탭이 상태와 편집을 함께 쥔다.
    UniquePtr<MeshCurveTools> curves_;
    SharedPtr<NameFindTab> nameFind_;
    // 문서의 메시를 읽는다(Release가 먼저 놓는다).
    SharedPtr<RelatedAssetBar> relatedAssets_;
    // 미리보기가 그리는 LOD를 여기에 알린다(Release가 먼저 푼다).
    UniquePtr<MeshSkeletonTools> skeleton_;
    // 미리보기의 메시를 받고 그 컴포넌트에 가중치를 쓴다(Release가 먼저 푼다).
    UniquePtr<MeshMorphTools> morphs_;
    // 자가 검사가 morphs_에 자기 메시를 보이는 중인지다. 미리보기의 메시를 넘기지 않는다.
    bool holdsMorphMesh_ = false;
    AssetDetailsContent details_{};
    // Details 상태와 그 인스턴스 배치다(세부 내용이 빌린다 — release까지 산다). 행 요소는 상태를
    // 약하게 잡는다.
    SharedPtr<MeshDetailsLayout> layout_;
    InspectorInstanceLayout instanceLayouts_[1]{};
    SharedPtr<ui::Element> viewport_;
    // 스킨 메시의 섹션 경계다. 미리보기가 빌린다(Release가 먼저 푼다).
    UniquePtr<MeshSectionBounds> sectionBounds_;
    UniquePtr<MeshPreview> preview_;
    // Details 상태와 viewport를 빌린다(Release가 먼저 놓는다).
    UniquePtr<MeshSectionMenu> sectionMenu_;
    SharedPtr<ui::DockManager> docks_;
    // Clothing 탭과 viewport를 빌린다(Release가 먼저 놓는다).
    UniquePtr<ClothPaintViewportTool> paintTool_;
    // 스켈레톤 도구와 칠하기 도구, viewport, 미리보기를 빌린다(Release가 먼저 놓는다).
    UniquePtr<SkeletalMeshViewTool> skeletalViewTool_;
    // 소켓·충돌 도구와 viewport, 미리보기를 빌린다(Release가 먼저 놓는다).
    UniquePtr<StaticMeshViewTool> viewTool_;
    MeshMaterialViews materialViews_;
    // 보기 도구와 Details 상태를 빌린다(Release가 먼저 놓는다).
    SharedPtr<StaticMeshUvRemoval> uvRemoval_;
    bool released_ = false;
};

} // namespace rocks::editor
