#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/MaterialLayerEdits.h"
#include "../PlatformStats/MaterialPlatformStatsPanel.h"
#include "../Preview/MaterialSettingsOpener.h"
#include "MaterialInstanceSaving.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class MaterialCookCatalog;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class PropertyGrid;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;
class EditorViewportModuleApi;
class MaterialEditorPreferences;
class MaterialInstanceDetails;
struct MaterialInstanceDetailsArgs;
enum class MaterialInstanceDetailsView : uint8;
class MaterialInstanceEditing;
class MaterialInstanceErrors;
class MaterialApplyFlow;
class MaterialDependencies;
class MaterialPlatformChoice;
class MaterialPreview;
enum class MaterialPreviewNotice : uint8;
struct MaterialPreviewValues;
class PreviewSceneTab;
class ShellAppliedEdits;
class ShellAssetBrowsing;
class ShellExtensions;
struct AssetEditorArgs;
struct MaterialApplyErrors;
struct MaterialPlatforms;
struct PanelSelfCheckContext;

// 인스턴스 창의 재료다. 포인터는 창의 Release까지 산다.
struct MaterialInstanceWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    // 세부 공장(Inspector)을 준다.
    ShellExtensions* extensions = nullptr;
    // 창의 명령 셋(Strata.MaterialInstanceEditor)이다.
    SharedPtr<ui::CommandSet> commandSet{};
    const MaterialCookCatalog* catalog = nullptr;
    MaterialEditorPreferences* preferences = nullptr;
    // Platform Stats가 견주는 형식과 고른 것이다. 하나라도 없으면 그 탭이 안내만 보인다.
    SharedPtr<const MaterialPlatforms> platforms{};
    MaterialPlatformChoice* platformChoice = nullptr;
    // 셰이더 오류를 볼 번역 대상이다. 없으면 오류를 보이지 않는다.
    Optional<material::MaterialTranslationTarget> target{};
    // 에셋의 창을 연다(실패는 스스로 알린다). 비면 오류 띠에 링크가 없다.
    Delegate<void(TypeId, AssetId)> openAsset{};
    // 미리보기 조명을 저장하고 Preview Scene Settings 탭을 만든다. 없으면 그 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    // 머티리얼 편집기 설정 화면을 연다. 없으면 미리보기 메뉴의 그 줄이 없다.
    const MaterialSettingsOpener* openSettings = nullptr;
};

// 머티리얼 인스턴스 창이다(Docs/Design/MaterialEditor 15.5절 — UE FMaterialInstanceEditor). 왼쪽이
// 미리보기, 오른쪽이 세부다. 편집은 바로 쿠킹되므로 Apply가 없다. 파라미터의 편집은
// MaterialInstanceEditing이, 줄은 MaterialInstanceDetails가 한다.
//
// 머티리얼 함수 인스턴스도 이 창에서 고친다(15.7절 — UE도 같은 편집기다). 그때는 Apply해야 레벨에
// 보이고, Platform Stats와 셰이더 수가 없다.
//
// 수명: SharedPtr로 만든다(명령과 경로 대화상자가 약하게 잡는다). 탭 내용은 독 영역이 쥐어 이
// 객체보다 오래 살 수 있다. 문서를 닫기 전에 Release를 부른다. UI 스레드 전용이다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<MaterialInstanceWindow>::TryMake(allocator, allocator);
//   if (window && window.Value()->Build({.editor = &args, .extensions = extensions, ...})) {
//       /* Docks()를 내용으로 */
//   }
class MaterialInstanceWindow final : public EnableSharedFromThis<MaterialInstanceWindow> {
public:
    explicit MaterialInstanceWindow(Allocator& allocator) noexcept;
    ~MaterialInstanceWindow() noexcept;

    MaterialInstanceWindow(const MaterialInstanceWindow&) = delete;
    MaterialInstanceWindow& operator=(const MaterialInstanceWindow&) = delete;

    // 창을 짓는다. args.openAsset은 옮겨 간다. 부모가 없거나 읽지 못해도 짓는다(Parent 칸에서
    // 고친다). 오류: 재료가 모자람 InvalidArgument, 부품 만들기의 오류. 실패하면 Release한 상태다.
    Result<void> Build(MaterialInstanceWindowArgs&& args) noexcept;

    // 세부와 편집과 미리보기를 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 밖에서 바뀐 것을 다시 읽고 세부와 미리보기를 맞춘다. 프레임마다 UI를 그리기 전에 부른다.
    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 함수 인스턴스의 창인가다.
    bool IsFunctionInstance() const noexcept {
        return isFunction_;
    }

    // 적용한 상태다(머티리얼 인스턴스면 null).
    const SharedPtr<MaterialApplyFlow>& Applying() const noexcept {
        return apply_;
    }

    // 미리보기다(툴바 문맥에서 창을 찾을 때와 시험).
    const SharedPtr<MaterialPreview>& Preview() const noexcept {
        return preview_;
    }

    // 편집과 세부다(Release 뒤에는 null — 시험).
    MaterialInstanceEditing* Editing() const noexcept {
        return editing_.Get();
    }

    MaterialInstanceDetails* Details() const noexcept {
        return details_.Get();
    }

    // 레이어 탭이다(함수 인스턴스거나 Release 뒤면 null — 시험).
    MaterialInstanceDetails* LayerDetails() const noexcept {
        return layerDetails_.Get();
    }

    bool IsReleased() const noexcept {
        return released_;
    }

    // Platform Stats다(함수 인스턴스면 null — 시험).
    const MaterialPlatformStatsPanel* PlatformStats() const noexcept {
        return platformStats_.Get();
    }

    // 셰이더 오류다(번역 대상이 없거나 Release 뒤면 null — 시험).
    const MaterialInstanceErrors* Errors() const noexcept {
        return errors_.Get();
    }

    // 오류가 난 셰이더를 가진 조상의 창을 연다(오류 띠의 링크). 그런 조상이 없으면 무동작이다.
    void OpenErrorOwner() noexcept;

    // 지금 결과에 닿지 않는 파라미터도 보이는가다. 바꾸면 다음에 여는 창의 처음 값으로 저장한다.
    bool ShowsInactive() const noexcept;
    void SetShowsInactive(bool isShown) noexcept;

    // 경로를 묻고 새 인스턴스를 만든다(UE Save Sibling, Save Child). Sibling은 이 인스턴스를 통째로
    // 복사한다. Child는 이 인스턴스가 부모이고 덮은 파라미터만 옮긴다. 결과는 알림으로 알린다.
    void SaveSibling() noexcept;
    void SaveChild() noexcept;
    // 물은 다음의 만들기다(시험은 대화상자 없이 부른다). 오류: 창이 닫혔으면 NotReady, 만들기의
    // 오류.
    Result<AssetId> SaveSiblingTo(StringView path) noexcept;
    Result<AssetId> SaveChildTo(StringView path) noexcept;

    // 경로를 묻고, 레이어의 한 자리에서 덮은 값을 담은 함수 인스턴스를 만들어 그 자리에
    // 넣는다(15.8절 7). 그 자리의 override는 지운다. 만들기는 되돌릴 수 없고 넣기는 되돌릴 수 있다.
    // 노드가 고를 함수를 정한 Layer Stack이면 만들기만 한다.
    void SaveLayerChild(Guid layerId, MaterialLayerSlot slot) noexcept;
    // 물은 다음의 만들기다. 오류: 위와 같고, 자리가 비었거나 없으면 NotFound, 레이어를 고칠 수
    // 없으면 PermissionDenied. 만든 뒤에 자리에 넣지 못하면 로그만 남긴다.
    Result<AssetId> SaveLayerChildTo(StringView path, Guid layerId,
                                     MaterialLayerSlot slot) noexcept;

    // self-test 검사다: 파라미터가 있는 부모(머티리얼이나 함수)를 만들어 이 인스턴스에 두고, 세부와
    // 거르기와 묶음 메뉴를 캡처한다. 함수 인스턴스면 적용까지 한다. 에셋을 만들므로 버려도 되는
    // 프로젝트에서만 한다. 부모는 그대로 둔다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    enum class SaveKind : uint8 {
        Sibling,
        Child,
    };

    Result<void> BuildPreview(const MaterialInstanceWindowArgs& args) noexcept;
    Result<void> BuildDetails(const MaterialInstanceWindowArgs& args) noexcept;
    Result<SharedPtr<MaterialInstanceDetails>>
    MakeDetails(const MaterialInstanceWindowArgs& args, MaterialInstanceDetailsView view) noexcept;
    // 두 패널이 같은 것을 거르게 한다.
    void SetShowsOnlyOverridden(bool isOnly) noexcept;
    // Platform Stats를 짓고 따라가게 한다(MaterialInstanceWindowStats.cpp).
    Result<void> BuildPlatformStats(const MaterialInstanceWindowArgs& args) noexcept;
    MaterialPlatformStatsPanel::Input PlatformStatsInput() const noexcept;
    void UpdatePlatformStats() noexcept;
    bool PlatformStatsNeedFrames() const noexcept;
    // 셰이더 오류의 띠와 저장된 판을 보인다는 알림이다(MaterialInstanceWindowErrors.cpp).
    Result<void> BuildErrors(const MaterialInstanceWindowArgs& args) noexcept;
    bool WantsErrors() const noexcept;
    void UpdateErrors() noexcept;
    void ShowErrors() noexcept;
    MaterialPreviewNotice PreviewNotice() const noexcept;
    // 함수 인스턴스의 적용한 상태와 미리보기 사본이다(MaterialInstanceWindowApply.cpp).
    Result<void> BuildApply(const MaterialInstanceWindowArgs& args) noexcept;
    Result<void> TrackPreviewSources() noexcept;
    Result<void> ReadApplyErrors(MaterialApplyErrors& out) noexcept;
    void UpdateApply() noexcept;
    void ShowFunctionOutput() noexcept;
    MaterialPreviewValues ReadPreviewValues() const noexcept;
    Result<void> BuildDocks(const MaterialInstanceWindowArgs& args) noexcept;
    Result<void> RegisterPreviewScene(const MaterialInstanceWindowArgs& args) noexcept;
    Result<void> BuildCommands(const MaterialInstanceWindowArgs& args) noexcept;
    // 쓰지 못한 편집을 알린다.
    void ShowRejected(StringView title, ErrorCode error) noexcept;
    void ShowPasteProblem(Text text) noexcept;
    Result<void> AskPath(SaveKind kind) noexcept;
    // base의 이름과 폴더에서 시작해 경로를 묻고 onChosen을 부른다. 실패는 알린다.
    Result<void> AskPathFrom(AssetId base, PathDialogCallback&& onChosen) noexcept;
    MaterialInstanceSaving Saving() const noexcept;
    void SaveTo(SaveKind kind, StringView path) noexcept;
    Text SaveFailedText() const noexcept;
    Result<void> ReadPath(AssetId asset, String& out) const noexcept;
    // self-test 검사의 부분이다. 부모는 스칼라·색(한 묶음)·스위치·꺼진 가지의 텍스처를 가진다.
    Result<AssetId> MakeCheckParent() noexcept;
    bool SetCheckParent(AssetId parent) noexcept;
    // object의 path 칸을 세부에서 고치듯 바꾼다.
    bool SetCheckValue(ObjectHandle object, StringView path, const FieldValue& value) noexcept;
    // 맞지 않는 텍스처의 줄과 경고 띠를 그린다. 값은 되돌린다.
    bool CheckWarnings(const PanelSelfCheckContext& context) noexcept;
    bool HasCheckOverrides(bool isOverridden) const noexcept;
    bool CheckGroupMenu(const PanelSelfCheckContext& context) noexcept;
    // Specular Profile 칸과 사용 대상을 검색으로 걸러 그린다
    // (MaterialInstanceWindowSettingsCheck.cpp). 값과 검색은 되돌린다.
    bool CheckSettings(const PanelSelfCheckContext& context) noexcept;
    bool CheckPlatformStats(const PanelSelfCheckContext& context) noexcept;
    // 레이어가 둘인 부모로 바꿔 레이어 탭과 에셋 고르는 메뉴를 그린다
    // (MaterialInstanceWindowLayersCheck.cpp). 부모는 되돌린다.
    Result<AssetId> MakeCheckLayersParent() noexcept;
    bool CheckLayers(const PanelSelfCheckContext& context) noexcept;
    bool CheckLayerRows(ui::PropertyGrid& grid, const PanelSelfCheckContext& context) noexcept;
    // 함수 인스턴스의 편집을 적용한다.
    bool CheckApply(const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    EditorAssetSession* assets_ = nullptr;
    ShellAssetBrowsing* browsing_ = nullptr;
    // 끄는 도중의 값을 화면에 보이게 한다(셸 밖이면 null).
    ShellAppliedEdits* appliedEdits_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    MaterialEditorPreferences* preferences_ = nullptr;
    const MaterialCookCatalog* catalog_ = nullptr;
    AssetId asset_{};
    ObjectHandle instance_{};
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<MaterialPreview> preview_;
    SharedPtr<PreviewSceneTab> previewScene_;
    UniquePtr<MaterialInstanceEditing> editing_;
    SharedPtr<MaterialInstanceDetails> details_;
    // 레이어 탭이다. 함수 인스턴스면 null이다.
    SharedPtr<MaterialInstanceDetails> layerDetails_;
    // 함수 인스턴스일 때만 있다. preview_가 가리키므로 preview_보다 나중에 놓는다.
    SharedPtr<MaterialApplyFlow> apply_;
    // 미리보기 사본을 만드는 데 쓴 에셋이다(사슬의 부모들과 함수).
    UniquePtr<MaterialDependencies> previewSources_;
    Array<AssetId> previewAssets_;
    // 미리보기가 보이는 출력 노드와, 그것을 고른 때의 MaterialInstanceEditing::Revision이다.
    Guid shownOutput_{};
    uint64 outputRevision_ = 0;
    // editing_의 revision을 따른다. editing_보다 먼저 놓는다.
    UniquePtr<MaterialPlatformStatsPanel> platformStats_;
    UniquePtr<MaterialInstanceErrors> errors_;
    // 띠의 이름을 읽은 때의 색인이다.
    uint64 shownErrorsIndex_ = 0;
    Delegate<void(TypeId, AssetId)> openAsset_{};
    bool isFunction_ = false;
    bool released_ = true;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
