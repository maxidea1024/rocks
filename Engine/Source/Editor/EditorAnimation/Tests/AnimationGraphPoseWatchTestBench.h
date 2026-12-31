#pragma once

#include "../Private/Graph/Watch/AnimationGraphPoseReader.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatch.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatches.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatching.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchList.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchName.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchNames.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchPanel.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchRow.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchState.h"
#include "../Private/Graph/Watch/AnimationGraphWatchedPose.h"
#include "AnimationGraphTargetTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/StringView.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Lists/ListView.h>

// 그래프 창의 자세 지켜보기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 28.3, 28.5절).
// OpenClip의 창에서 클립 노드 하나가 돈다. 클립은 커브 m0을 늘 ClipWeight로 낸다.
namespace rocks::editor::animation_graph_editor_test_support {

struct PoseWatchBench : TargetBench {
    static constexpr float ClipWeight = 0.75f;
    // 클립과 결과 노드에서 떨어진 자리다.
    static constexpr Vec2 SecondSpot{-300, 600};

    AnimationGraphPoseWatching& Watching() const noexcept {
        return *graphWindow->Watching();
    }

    const AnimationGraphPoseWatches& Watches() const noexcept {
        return Watching().Watches();
    }

    const AnimationGraphPoseWatch* Watched(Guid node) const noexcept {
        return Watches().Find(node);
    }

    bool IsLasting(Guid node) const noexcept {
        const AnimationGraphPoseWatch* const watch = Watched(node);
        return watch != nullptr && !watch->isTemporary;
    }

    bool IsTemporary(Guid node) const noexcept {
        const AnimationGraphPoseWatch* const watch = Watched(node);
        return watch != nullptr && watch->isTemporary;
    }

    // 문서에 없는 노드면 빈 글이다.
    StringView NameOf(Guid node) const noexcept {
        const AnimationGraphPoseWatchName* const name = Watching().Names().Find(node);
        return name != nullptr ? name->name.View() : StringView();
    }

    StringView GraphNameOf(Guid node) const noexcept {
        const AnimationGraphPoseWatchName* const name = Watching().Names().Find(node);
        return name != nullptr ? name->graphName.View() : StringView();
    }

    AnimationGraphPoseWatchState StateOf(Guid node) const noexcept {
        return Watching().StateOf(node);
    }

    const AnimationGraphWatchedPose* PoseOf(Guid node) const noexcept {
        return Watching().Poses().Find(node);
    }

    bool CanToggle() const noexcept {
        return content.commands->IsEnabled(AnimationGraphEditorTogglePoseWatchCommand);
    }

    // 고른 노드에 Toggle Pose Watch를 한다.
    bool ToggleSelected() noexcept {
        return CanToggle() &&
               content.commands->Execute(AnimationGraphEditorTogglePoseWatchCommand) && Frame();
    }

    // node만 고르고 Toggle Pose Watch를 한다.
    bool Toggle(Guid node) noexcept {
        return Select(node) && ToggleSelected();
    }

    template <usize Count>
    bool SelectAll(const Guid (&nodes)[Count]) noexcept {
        Canvas().SetSelection(Span<const Guid>(nodes, Count));
        return Frame();
    }

    bool RemoveNode(Guid node) noexcept {
        nodegraph::GraphCommandList list(screen.allocator);
        return list.RemoveNodes(Canvas().Graph(), Span<const Guid>(&node, 1)) && Execute(list) &&
               Settle();
    }

    // 캐릭터의 커브에서 읽은 것이 아니라 지켜본 노드가 낸 커브다. 없으면 -1이다.
    float CurveOf(Guid node, StringView curve) noexcept {
        const AnimationGraphWatchedPose* const pose = PoseOf(node);
        const auto name = assets.env.names.TryIntern(curve);
        CHECK(name);
        return pose != nullptr && name && pose->curves.Contains(name.Value())
                   ? pose->curves.Get(name.Value(), 0.0f)
                   : -1.0f;
    }

    // --- 탭 ---

    bool OpenTab() noexcept {
        return content.docks->OpenTab(AnimationGraphEditorPoseWatchTab) && Settle();
    }

    AnimationGraphPoseWatchPanel& Panel() const noexcept {
        return *graphWindow->PoseWatch();
    }

    AnimationGraphPoseWatchList& Lines() const noexcept {
        return *Panel().List();
    }

    AnimationGraphPoseWatchRow* Row(Guid node) const noexcept {
        return Lines().FindRow(node);
    }

    // 목록의 줄이 차례대로 nodes인지다.
    template <usize Count>
    bool Lists(const Guid (&nodes)[Count]) const noexcept {
        bool isSame = Lines().RootCount() == Count;
        for (uint32 index = 0; isSame && index < Count; ++index) {
            const AnimationGraphPoseWatch* const watch = Lines().WatchOf(Lines().RootKey(index));
            isSame = watch != nullptr && watch->node == nodes[index];
        }

        return isSame;
    }

    bool IsRowSelected(Guid node) const noexcept {
        const AnimationGraphPoseWatch* const watch = Watched(node);
        return watch != nullptr && Lines().List()->IsSelected(watch->order);
    }

    // 다른 것은 풀지 않는다.
    bool SelectRow(Guid node) noexcept {
        const AnimationGraphPoseWatch* const watch = Watched(node);
        return watch != nullptr && Lines().List()->SetItemSelection(watch->order, true) && Frame();
    }

    bool SelectOnlyRow(Guid node) noexcept {
        Lines().List()->ClearSelection();
        return SelectRow(node);
    }

    // 목록에 초점을 두고 key를 눌렀다 놓는다.
    bool PressKey(input::Key key) noexcept {
        return screen.app.SetFocus(0, *Lines().List()) && screen.Key(key) &&
               screen.Key(key, false) && Settle();
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support
