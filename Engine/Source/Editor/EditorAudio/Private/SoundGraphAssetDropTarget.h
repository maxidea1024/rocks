#pragma once

#include "SoundGraphEditing.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphDropSpot.h>
#include <Object/AssetId.h>
#include <SoundGraphTools/SoundGraphAssetDrop.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AssetDragOperation;
class EditorNotifications;
class GraphCanvas;

// 놓기를 받을 창의 재료다. 가리키는 것은 Stop까지 산다.
struct SoundGraphAssetDropArgs {
    SoundGraphEditTarget target;
    GraphCanvas* canvas = nullptr;
    EditorNotifications* notifications = nullptr;
    AssetId asset{};
};

// SoundGraph 창의 그래프에 Asset Browser의 에셋을 끌어 놓기다(Docs/Design/AudioSystem 3.60a.8절 —
// UE MetaSound의 에셋 놓기). SoundClip과 WaveTableBank는 노드의 입력이나 핀 값이 되고,
// SoundGraphPatch는 Patch 노드가 된다. 받지 않는 까닭은 끌기 표시에 적는다. 판정은 패키지를 열지
// 않는다.
//
// 사용 예(창의 캔버스 처리기):
//   canvas->SetDropHandler({.over = ... return assetDrop_.Judge(spot, event); ...,
//                           .drop = ... return assetDrop_.Drop(spot, event); ...,
//                           .leave = ... assetDrop_.Leave(event); ...});
//
// UI 스레드 전용이다.
class SoundGraphAssetDropTarget final {
public:
    explicit SoundGraphAssetDropTarget(Allocator& allocator) noexcept;

    SoundGraphAssetDropTarget(const SoundGraphAssetDropTarget&) = delete;
    SoundGraphAssetDropTarget& operator=(const SoundGraphAssetDropTarget&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(const SoundGraphAssetDropArgs& args) noexcept;
    // 재료를 놓는다. 그 뒤에는 아무 연산도 받지 않는다.
    void Stop() noexcept;

    // spot에 놓을 수 있는지다. 에셋 끌기가 아니면 Unhandled다.
    ui::DragOverReply Judge(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;
    // 놓는다. 노드 메뉴를 여는 자리면 메뉴에서 고른 뒤에 문서가 바뀐다. 처리했으면 참이다.
    bool Drop(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;

private:
    enum class Action : uint8;
    struct Plan;

    // 끄는 항목을 판정하고, 받으면 assets_와 type_을 채운다.
    Plan PlanDrop(const GraphDropSpot& spot, const ui::DragEvent& event,
                  const AssetDragOperation& drag) noexcept;
    Plan PlanPatches(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    Plan PlanPin(const GraphPinRef& pin, Guid graph) noexcept;
    // 끄는 Patch가 이 Patch를(다른 Patch를 거쳐서라도) 부르는지다. 저장된 색인을 본다.
    bool CallsThisPatch(const ui::DragEvent& event) noexcept;
    Result<bool> FindThisPatch() noexcept;

    soundgraph::SoundGraphDroppedAssets Dropped() const noexcept;
    bool DropOnPin(const GraphPinRef& pin, Guid graph) noexcept;
    bool PlaceInput(Guid graph, Vec2 point) noexcept;
    bool OpenMenu(const GraphDropSpot& spot, bool setValue, uint32 user) noexcept;
    // 메뉴를 열 때 둔 menuAssets_를 놓는다.
    void PlaceNode(Name type, Guid graph, Vec2 point, bool setValue) noexcept;
    bool PlacePatches(Guid graph, Vec2 point) noexcept;
    void Select(Guid node) noexcept;

    Allocator& allocator_;
    SoundGraphAssetDropArgs args_{};
    // 마지막 판정이 받은 에셋이다.
    Array<Guid> assets_;
    // 노드 메뉴가 놓을 에셋이다. 메뉴가 열린 동안의 다른 끌기 판정과 섞이지 않는다.
    Array<Guid> menuAssets_;
    soundgraph::SoundPinType menuType_ = soundgraph::SoundPinType::Clip;
    soundgraph::SoundPinType type_ = soundgraph::SoundPinType::Clip;
    // 재귀 검사의 앞 결과다. 같은 끌기와 같은 색인이면 다시 걷지 않는다.
    WeakPtr<ui::DragOperation> checkedDrag_;
    uint64 checkedRevision_ = 0;
    bool checkedResult_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
