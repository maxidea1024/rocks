#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/MaterialLayerEdits.h"
#include "../MaterialDependencies.h"
#include "MaterialInstanceGroups.h"
#include "MaterialInstanceTextureCheck.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::ui {

class ActionButton;
class Element;
class StackPanel;
struct PropertyGridCustomFilter;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialInstanceEditing;
struct MaterialInstanceAssetText;
struct MaterialInstanceRow;
struct MaterialInstanceRowLabel;

// 세부 패널이 보일 줄을 거르는 것이다.
struct MaterialInstanceFilter {
    // 지금 결과에 닿지 않는 파라미터도 보이는가다(툴바의 Show Inactive).
    bool showInactive = false;
    // 덮은 것만 보이는가다(Show Only Overridden Parameters).
    bool onlyOverridden = false;

    friend bool operator==(const MaterialInstanceFilter&,
                           const MaterialInstanceFilter&) noexcept = default;
};

// 이 패널이 보이는 것이다.
enum class MaterialInstanceDetailsView : uint8 {
    // 세부 탭이다: 레이어 밖의 파라미터와 속성.
    Parameters,
    // Layer Parameters 탭이다: 레이어와 그 안의 파라미터(15.8절).
    Layers,
};

// 세부 패널의 재료다. details는 셸이 준 Inspector 재료이고 makeDetails는 셸 세부 공장이다. 포인터는
// Stop까지 산다.
struct MaterialInstanceDetailsArgs {
    AssetDetailsArgs details{};
    AssetDetailsFactory makeDetails{};
    // Start가 끝난 편집이다. 줄이 바뀌면(SetOnRowsChanged) 부른 쪽이 NoteRowsChanged를 부른다.
    MaterialInstanceEditing* editing = nullptr;
    MaterialInstanceDetailsView view = MaterialInstanceDetailsView::Parameters;
    EditorPackageSet* packages = nullptr;
    const material::MaterialNodeCatalog* catalog = nullptr;
    MaterialInstanceFilter filter{};
    // 에셋의 경로를 준다(툴팁의 "Found in").
    Delegate<Result<void>(AssetId, String&)> readPath{};
    // 같은 부모의 새 인스턴스와, 이 인스턴스를 부모로 한 새 인스턴스를 만든다. 비면 단추가 꺼진다.
    Delegate<void()> saveSibling{};
    Delegate<void()> saveChild{};
    // 레이어의 한 자리에서 덮은 값을 담은 함수 인스턴스를 만들어 그 자리에 넣는다(Layers만). 비면
    // 단추가 꺼진다.
    Delegate<void(Guid layerId, MaterialLayerSlot slot)> saveLayerChild{};
    // 사용자가 보기 메뉴에서 Show Only Overridden Parameters를 바꿨을 때 부른다(저장).
    Delegate<void(bool)> onOnlyOverriddenChanged{};
    // 묶음의 복사와 붙여 넣기가 쓰는 clipboard다. 비면 두 메뉴가 꺼진다.
    ui::Platform platform{};
    // 붙여 넣기에서 읽지 못한 것을 알린다(비면 로그만).
    Delegate<void(Text)> notify{};
};

// 머티리얼 인스턴스 창의 세부 패널이다(Docs/Design/MaterialEditor 15.5절 — UE
// FMaterialInstanceParameterDetails). Inspector 하나에 묶음마다의 파라미터, 속성 override, 사용
// 대상, 후처리 줄을 UE의 순서로 놓는다. 값은 MaterialInstanceEditing의 대리 객체가 갖는다.
//
// view가 Layers면 레이어 탭이다(15.8절 — UE SMaterialLayersFunctionsInstanceTree). 레이어마다 묶음
// 하나이고 맨 위 레이어부터다. 한 편집에 두 패널을 함께 이을 수 있다. 레이어만 고치는 편집
// (EditsOnlyLayers)이면 덮기와 되돌리기, 저장 단추가 없고 파라미터는 함수의 기본값을 꺼진 채
// 보인다.
//
// 수명: SharedPtr로 만든다(줄이 약하게 잡는다). Element는 창이 쥐어 이 객체보다 오래 살 수 있다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   auto details = SharedPtr<MaterialInstanceDetails>::TryMake(allocator, allocator);
//   if (auto started = details.Value()->Start(Move(args)); !started) { return started; }
//   editing.SetOnRowsChanged(...);   // details.Value()->NoteRowsChanged()
//   ... 프레임마다 editing.Flush(); details.Value()->Update();
//   details.Value()->Stop();   // editing을 놓기 전에
class MaterialInstanceDetails final : public EnableSharedFromThis<MaterialInstanceDetails> {
public:
    explicit MaterialInstanceDetails(Allocator& allocator) noexcept;
    ~MaterialInstanceDetails() noexcept;

    MaterialInstanceDetails(const MaterialInstanceDetails&) = delete;
    MaterialInstanceDetails& operator=(const MaterialInstanceDetails&) = delete;

    // 내용을 짓는다. 오류: 재료가 모자람 InvalidArgument, 세부 공장이 대상 바꾸기를 못 함
    // Unsupported, 공장의 오류. 실패하면 시작하지 않은 상태다.
    Result<void> Start(MaterialInstanceDetailsArgs&& args) noexcept;

    // 줄을 비우고 편집에서 손을 뗀다(여러 번 불러도 된다).
    void Stop() noexcept;

    const SharedPtr<ui::Element>& Element() const noexcept {
        return content_.element;
    }

    const ModuleLease& Lease() const noexcept {
        return content_.lease;
    }

    const MaterialInstanceFilter& Filter() const noexcept {
        return args_.filter;
    }

    void SetFilter(const MaterialInstanceFilter& filter) noexcept;

    // 편집의 줄이나 레이어 스택이 바뀌었다. 다시 지을 때까지 묶음의 동작은 아무 일도 하지 않는다.
    void NoteRowsChanged() noexcept;

    // 값이 바뀌어 보일 줄이 달라졌으면 다시 짓게 한다. 프레임마다 부른다.
    void Update() noexcept;

private:
    // 짓기에 쓴 상태다. 달라지면 다시 짓는다.
    struct ShownState {
        explicit ShownState(Allocator& allocator) noexcept : rows(allocator), findings(allocator) {
        }

        // 줄마다 보이는가다.
        Array<bool> rows;
        // 줄마다 텍스처를 검사한 결과다(15.5c절).
        Array<MaterialTextureFinding> findings;
        usize unknownOverrides = 0;
        ErrorCode error = ErrorCode::None;
        bool hasParent = false;
        bool isReadOnly = false;
        bool areLayersReadOnly = false;
    };

    // 한 번에 더할 줄들이다. Inspector가 받을 때까지 줄이 빌리는 것을 갖는다.
    struct RowBatch;

    // groups_의 first부터 끝까지를 놓을 자리다. outer는 바깥 Inspector 묶음의 tag다(없으면 비었다).
    struct GroupPlace {
        StringView category{};
        StringView outer{};
        usize first = 0;
    };

    // Inspector에 더 놓을 수 있는 수다.
    struct GroupRoom {
        usize rows = 0;
        usize groups = 0;
        bool isFull = false;
    };

    using LayerChange = Delegate<Result<bool>(MaterialLayerStackView&, usize)>;

    Result<void> BuildLayout(InspectorLayoutBuilder& layout) noexcept;
    // 함수 인스턴스에 없는 머티리얼 속성을 숨긴다.
    static Result<void> HideMaterialProperties(InspectorLayoutBuilder& layout) noexcept;
    // 줄을 만들지 못한 까닭이다(shown_.error).
    Text ParentProblemText() const noexcept;
    Result<void> BuildParameters(InspectorLayoutBuilder& layout,
                                 Span<const MaterialInstanceRowLabel> labels) noexcept;
    Result<void> AddGroups(InspectorLayoutBuilder& layout,
                           Span<const MaterialInstanceRowLabel> labels, const GroupPlace& place,
                           GroupRoom& room) noexcept;
    Result<void> AddGroup(InspectorLayoutBuilder& layout,
                          Span<const MaterialInstanceRowLabel> labels, const GroupPlace& place,
                          usize group, GroupRoom& room) noexcept;
    // 파라미터 묶음 뒤의 줄이다: 부모를 읽지 못한 까닭, 남은 override, 저장 단추.
    Result<void> AddTrailingRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddUsageGroup(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSceneTextures(InspectorLayoutBuilder& layout) noexcept;
    // row 줄의 이름과 값 칸이다.
    Result<void> AppendParameterRow(usize row, const MaterialInstanceRowLabel& label,
                                    RowBatch& batch) noexcept;
    Text MakeToolTip(const MaterialInstanceRow& row,
                     const MaterialInstanceRowLabel& label) const noexcept;

    Result<SharedPtr<ui::Element>> MakeMessage(Allocator& allocator, const Text& text,
                                               bool isWarning) const noexcept;
    Result<SharedPtr<ui::Element>> MakeUnknownRow(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeSaveRow(Allocator& allocator) noexcept;
    // 빈 자리로 오른쪽에 민 Save Sibling과 Save Child다. extra가 있으면 그 앞에 놓는다.
    Result<void> AppendSaveButtons(Allocator& allocator, ui::StackPanel& row,
                                   const SharedPtr<ui::Element>& extra) noexcept;
    Result<SharedPtr<ui::ActionButton>> MakeButton(Allocator& allocator, const Text& text,
                                                   const Text& toolTip, bool isEnabled,
                                                   Delegate<void()>&& onClicked) const noexcept;

    // 검사한 텍스처는 textures_로 따라간다.
    Result<void> ReadShownState(ShownState& out) noexcept;
    Result<void> CheckTextures(ShownState& out) noexcept;
    bool IsShown(usize row) const noexcept;
    bool AnyShown(Span<const usize> rows) const noexcept;
    bool IsReadOnly() const noexcept;
    bool AreLayersReadOnly() const noexcept;
    bool HasParent() const noexcept;
    bool AcceptsCurve(usize row, AssetId curve) const noexcept;
    // 미룬 읽기를 먼저 한다. 줄이 바뀌어 group이 더는 그 묶음이 아니면 거짓이다.
    bool FlushRows(usize group) noexcept;
    // group과 그 안의 줄을 모두 켜거나 끈다(undo 하나).
    void SetGroupOverridden(usize group, bool isOverridden) noexcept;
    void RemoveUnknownOverrides() noexcept;
    Result<SharedPtr<ui::PropertyGridCustomFilter>> MakeCustomFilter() noexcept;
    // group과 그 안의 값을 글로 복사하고 붙인다(MaterialInstanceDetailsCopy.cpp).
    void CopyGroup(usize group) noexcept;
    void PasteGroup(usize group) noexcept;
    bool CanPaste() const noexcept;
    MaterialInstanceAssetText AssetText() const noexcept;

    // 레이어 탭이다(MaterialInstanceDetailsLayers.cpp).
    Result<void> BuildLayers(InspectorLayoutBuilder& layout,
                             Span<const MaterialInstanceRowLabel> labels) noexcept;
    Result<void> AddLayersBar(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddLayersMessage(InspectorLayoutBuilder& layout, const Text& text,
                                  bool isWarning) noexcept;
    Result<void> AddLayer(InspectorLayoutBuilder& layout,
                          Span<const MaterialInstanceRowLabel> labels, usize index,
                          GroupRoom& room) noexcept;
    Result<SharedPtr<ui::Element>> MakeLayersBar(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeLayerHeader(Allocator& allocator, Guid layerId) noexcept;
    // 에셋 줄의 값 칸이다: 에셋 칸과 거르기 토글, 인스턴스면 아래에 Save Child.
    Result<SharedPtr<ui::Element>> MakeLayerAsset(Allocator& allocator, Guid layerId,
                                                  MaterialLayerSlot slot) noexcept;
    Result<SharedPtr<ui::Element>> MakeLayerFilter(Allocator& allocator, Guid layerId,
                                                   MaterialLayerSlot slot) noexcept;
    // 레이어 묶음에 놓을 에셋 줄이다.
    InspectorCustomRow MakeLayerAssetRow(Guid layerId, MaterialLayerSlot slot) noexcept;
    // 보이지 않게 한 레이어의 파라미터인가다. 그런 줄은 꺼진 채 보인다.
    bool IsInHiddenLayer(const MaterialInstanceRow& row) const noexcept;
    AssetId LayerFunction(Guid layerId, MaterialLayerSlot slot) const noexcept;
    // 부모의 같은 레이어에 든 함수다. 부모에 없는 레이어면 null이다.
    AssetId ParentLayerFunction(Guid layerId, MaterialLayerSlot slot) const noexcept;
    bool IsLayerRestricted(Guid layerId, MaterialLayerSlot slot) const noexcept;
    bool AcceptsLayerFunction(Guid layerId, MaterialLayerSlot slot, AssetId asset) const noexcept;
    void SetLayerFunction(Guid layerId, MaterialLayerSlot slot, AssetId function) noexcept;
    void AddLayerOnTop() noexcept;
    void RelinkLayers() noexcept;
    void ResetLayers() noexcept;
    void DropLayer(Guid moved, Guid target, bool isAbove) noexcept;
    // layerId 레이어의 번호로 change를 부른다(undo 하나). 실패는 로그에 남긴다.
    // 바꿨으면 참이다. 실패는 로그에 남긴다.
    bool EditLayer(Guid layerId, StringView title, const LayerChange& change) noexcept;
    bool EditLayers(StringView title,
                    const Delegate<Result<bool>(MaterialLayerStackView&)>& change) noexcept;

    Allocator& allocator_;
    MaterialInstanceDetailsArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    AssetDetailsContent content_{};
    InspectorRefreshRequest refresh_;
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    // 마지막으로 지은 묶음이다(메뉴가 쓴다). 줄이 바뀌면 다시 지을 때까지 빈다.
    Array<MaterialInstanceGroup> groups_;
    ShownState shown_;
    // 빈 자리가 있던 레이어다. 함수를 고른 뒤에도 묶음을 펼쳐 둔다.
    Array<Guid> openedLayers_;
    // 검사한 텍스처와 노드의 처음 텍스처다. 설정이 바뀌면 다시 검사한다.
    MaterialDependencies textures_;
    // 마지막으로 살핀 대리 문서의 revision이다.
    uint64 seenRevision_ = 0;
    // 그때 텍스처를 검사했는가다(material_editor.check_instance_textures).
    bool checkedTextures_ = false;
    // 함수 인스턴스의 세부다.
    bool isFunction_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
