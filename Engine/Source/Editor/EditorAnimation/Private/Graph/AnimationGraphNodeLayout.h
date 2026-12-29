#pragma once

#include "AnimationGraphNameIssues.h"
#include "AnimationGraphNameLists.h"

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <GraphView/GraphPinValueList.h>
#include <GraphView/GraphPinValueWriter.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCells;
class AnimationGraphMembersView;
class AnimationGraphSignatures;
class GraphNodeEditing;
class GraphNodeObject;
class GraphViewModel;

// 재료다. 포인터가 가리키는 것은 Release까지 산다.
struct AnimationGraphNodeLayoutArgs {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    const AnimationGraphSignatures* signatures = nullptr;
    // 보이는 노드의 대리 편집이다.
    const GraphNodeEditing* shown = nullptr;
    AnimationGraphNameLists* lists = nullptr;
    AnimationCells* cells = nullptr;
    SharedPtr<GraphViewModel> model{};
    SharedPtr<AnimationGraphMembersView> members{};
    AssetId asset{};
    // 하지 못한 편집을 창 알림으로 보인다. 글과 보조 글이다.
    Delegate<void(Text&&, Text&&)> notify{};
    // Slot Manager를 열고 그 슬롯을 고른다. None이면 열기만 한다. 비면 단추가 없다.
    Delegate<void(Name)> openSlotManager{};
};

// 애니메이션 그래프 노드의 Inspector 배치다(Docs/Design/AnimationGraph 24.8.3절). 속성은 필드 줄
// 그대로 두고 다음을 더한다: 없는 이름의 노란 표시, 슬롯 칸 옆의 Slot Manager 단추, 받는 에셋의
// 판정, 입력 pose의 이름 칸, 부르는 노드의 파라미터 확인란, 노드 하나의 입력 핀 값.
//
// 사용 예(AnimationGraphDetails):
//   layouts[0] = layout->MakeLayout();   // AssetDetailsArgs::instanceLayouts
//   layout->Start({.packages = &packages, ...});
//   layout->Sync();      // 프레임마다. 줄의 구성이 바뀌었으면 다시 짓게 한다
//   layout->Release();   // 그 뒤 남은 줄은 아무 일도 하지 않는다
//
// 수명: 세부 내용을 놓은 뒤 놓는다. 줄의 요소는 더 오래 살아도 된다. UI 스레드 전용이다.
class AnimationGraphNodeLayout final : public EnableSharedFromThis<AnimationGraphNodeLayout> {
public:
    explicit AnimationGraphNodeLayout(Allocator& allocator) noexcept;
    ~AnimationGraphNodeLayout() noexcept;

    AnimationGraphNodeLayout(const AnimationGraphNodeLayout&) = delete;
    AnimationGraphNodeLayout& operator=(const AnimationGraphNodeLayout&) = delete;

    // 이 객체를 부르는 배치다. 보기를 놓을 때까지 둘 다 산다. Start 전에는 아무것도 꾸미지 않는다.
    InspectorInstanceLayout MakeLayout() noexcept;

    void Start(AnimationGraphNodeLayoutArgs&& args) noexcept;
    void Release() noexcept;

    // 문서, 스켈레톤, 불린 그래프, 읽기 전용이 바뀌었으면 줄을 맞춘다.
    void Sync() noexcept;
    bool NeedsSync() const noexcept;

private:
    // 줄을 정하는 것들이 바뀌었는지 보는 번호다.
    struct Stamp {
        bool operator==(const Stamp&) const noexcept = default;

        uint64 graph = 0;
        AssetId skeleton{};
        uint64 skeletonEdits = 0;
        uint64 calledEdits = 0;
        uint64 calledSignature = 0;
        uint32 types = 0;
        bool canEdit = false;
    };

    // 부르는 노드의 "Parameters" 묶음이다.
    enum class CallState : uint8 {
        // 부르는 노드가 아니거나 그래프를 고르지 않았다.
        None,
        Listed,
        // 불린 그래프를 읽을 수 없다.
        Unreadable
    };

    // 고른 노드에서 읽은 것이다.
    struct Plan {
        explicit Plan(Allocator& allocator) noexcept
            : readers(allocator), issues(allocator), assets(allocator), pins(allocator),
              parameters(allocator), key(allocator) {
        }

        // 노드의 종류가 모두 같고 이 카탈로그의 것인지다. 아니면 꾸미지 않는다.
        bool isUniform = false;
        AnimationNodeKind kind = AnimationNodeKind::Value;
        // 노드 하나를 골랐으면 그 자리다. 아니면 비었다.
        AnimationGraphMemberNode place{};
        // 이름이 노드마다 달라야 하는데 여럿을 골랐다.
        bool locksName = false;
        // 고른 것이 Slot 노드인지와 그 슬롯이다. 노드마다 다르면 슬롯은 None이다.
        bool hasSlots = false;
        Name slot{};
        AssetId called{};
        CallState call = CallState::None;
        Array<AnimationNameReader> readers;
        Array<AnimationNameIssue> issues;
        // 에셋 칸의 경로다.
        Array<String> assets;
        Array<GraphPinValueEntry> pins;
        Array<AnimationCallParameterChoice> parameters;
        // 줄의 구성을 적은 글이다. 같으면 다시 짓지 않는다. 값은 들지 않는다.
        String key;
    };

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> EditNames(InspectorLayoutBuilder& layout) noexcept;
    // 슬롯 칸이면 뒤에 Slot Manager 단추를 단다.
    void AddSlotButton(InspectorFieldEdit& edit) noexcept;
    Result<void> EditAssets(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddInputPoseName(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddCallParameters(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddPins(InspectorLayoutBuilder& layout) noexcept;

    Result<void> ReadPlan(Plan& out) const noexcept;
    // 노드 하나의 이름과 에셋 칸을 읽는다.
    Result<void> ReadNode(const GraphNodeObject& object, const AnimationGraphMemberNode& place,
                          AnimationNameIssueFinder& finder, Plan& out) const noexcept;
    // 노드 하나를 골랐을 때 문서에서 읽는 것이다.
    Result<void> ReadPlace(Plan& out) const noexcept;
    Result<void> ReadCall(const AnimationGraphNodeContext& context, Plan& out) const noexcept;
    Result<void> WriteKey(Plan& out) const noexcept;
    Stamp ReadStamp() const noexcept;
    // 그래프의 스켈레톤이다. 고르지 않았거나 읽을 수 없으면 비어 있다.
    AssetId ReadSkeleton() const noexcept;
    uint64 EditsOf(AssetId asset) const noexcept;
    bool CanEdit() const noexcept;

    Result<SharedPtr<ui::Element>> MakeNameCell(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeSlotButton(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeParameterCell(Name parameter, Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakePinCell(Name pin, Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeCallNotice(Allocator& allocator) noexcept;
    // 파라미터를 핀으로 내거나 뺀다.
    void SetParameterPin(Name parameter, bool isPin) noexcept;
    Result<void> BuildParameterPin(Name parameter, bool isPin,
                                   nodegraph::GraphCommandList& out) const noexcept;
    void ResetPin(Name pin) noexcept;
    // 지금 계획의 것이다. 없으면 null이다. 줄은 다시 지어질 때까지 앞 계획의 것이라 번호 대신
    // 이름으로 찾는다.
    AnimationCallParameterChoice* FindParameter(Name parameter) noexcept;
    const GraphPinValueEntry* FindPin(Name pin) const noexcept;
    // Details가 고르게 할 에셋인지다.
    bool Accepts(AssetId asset, bool isGraph) const noexcept;

    Allocator& allocator_;
    AnimationGraphNodeLayoutArgs args_{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    GraphPinValueWriter writer_;
    Plan plan_;
    Stamp stamp_{};
};

} // namespace rocks::editor
