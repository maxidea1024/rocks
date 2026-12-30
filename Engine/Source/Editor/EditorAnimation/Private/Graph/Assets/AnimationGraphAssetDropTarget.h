#pragma once

#include "../Members/AnimationGraphMemberChange.h"
#include "AnimationDraggedAssets.h"

#include <AnimationGraphTools/AnimationGraphAssetEdits.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphDropSpot.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphSignatures;
class GraphCanvas;

// 놓기를 받을 창의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphAssetDropArgs {
    AnimationGraphMemberTarget target;
    // 열린 창들의 적용한 서명이다.
    const AnimationGraphSignatures* signatures = nullptr;
    AssetId asset{};
    // 놓지 못했다는 창 알림을 띄운다. 글과 까닭이다.
    Delegate<void(Text&&, Text&&)> notify{};
};

// 애니메이션 그래프 창의 캔버스에 Asset Browser의 에셋을 끌어 놓기다(Docs/Design/AnimationGraph
// 27.2절). 빈 곳이면 재생 노드나 부르는 노드를, 상태 기계면 상태를 만들고, 핀이면 이으며, 에셋을
// 쓰는 노드나 상태의 위면 에셋을 바꾼다. 할 일이나 놓을 수 없는 까닭을 끌기 장식에 적는다.
//
// 사용 예(창의 캔버스 처리기):
//   canvas.SetDropHandler({.over = ... return assetDrop_.Judge(spot, event); ...,
//                          .drop = ... return assetDrop_.Drop(canvas, spot, event); ...,
//                          .leave = ... assetDrop_.Leave(event); ...,
//                          .takesNodes = true});
//
// UI 스레드 전용이다.
class AnimationGraphAssetDropTarget final {
public:
    explicit AnimationGraphAssetDropTarget(Allocator& allocator) noexcept;

    AnimationGraphAssetDropTarget(const AnimationGraphAssetDropTarget&) = delete;
    AnimationGraphAssetDropTarget& operator=(const AnimationGraphAssetDropTarget&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(AnimationGraphAssetDropArgs&& args) noexcept;
    // 재료를 놓는다. 그 뒤에는 아무 끌기도 받지 않는다. notify 안에서 불러도 된다.
    void Stop() noexcept;

    // spot에 놓을 수 있는지다. 에셋 끌기가 아니면 Unhandled다.
    ui::DragOverReply Judge(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;
    // 마지막 판정이 받은 것이면 놓는다. 놓았으면 canvas에서 만들거나 고친 노드를 고르고 참이다.
    bool Drop(GraphCanvas& canvas, const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;

private:
    // hint는 받으면 할 일, 받지 않으면 그 까닭이다.
    struct Verdict {
        bool isAccepted = false;
        AnimationAssetDropPlan plan{};
        Text hint{};
    };

    AnimationDraggedAssets::Sources Sources() const noexcept;
    // 문서, 스켈레톤, 부르는 관계는 부를 때마다 새로 본다.
    Verdict MakeVerdict(const GraphDropSpot& spot) noexcept;
    // 스켈레톤이나 부르는 관계 때문에 놓을 수 없는 까닭이다. 없으면 빈 Text다.
    Text FindMisfit() noexcept;
    Text BlockedText(const AnimationAssetDropPlan& plan) const noexcept;
    // 메시 공간 가산 블렌드와 그렇지 않은 블렌드는 서로 바꾸지 못한다. 바꿀 수 있으면 빈 Text다.
    Text BlendMismatchText(const AnimationAssetDropPlan& plan) const noexcept;
    Text AcceptedText(const AnimationAssetDropPlan& plan, uint32 lostConnections) const noexcept;
    // 이름을 읽을 수 없으면 빈 Text다.
    Text NameOf(AssetId asset) const noexcept;
    void NotifyFailed(Text&& reason) noexcept;

    Allocator& allocator_;
    AnimationGraphAssetDropArgs args_{};
    // dragged_를 읽은 끌기다.
    WeakPtr<ui::DragOperation> read_;
    AnimationDraggedAssets dragged_;
    // 마지막 Judge의 판정이다. 받지 않은 자리에 놓아도 Drop이 온다.
    bool isAccepted_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
