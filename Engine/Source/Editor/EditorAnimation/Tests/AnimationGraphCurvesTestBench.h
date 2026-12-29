#pragma once

#include "../Private/Graph/Curves/AnimationGraphCurve.h"
#include "../Private/Graph/Curves/AnimationGraphCurveFilter.h"
#include "../Private/Graph/Curves/AnimationGraphCurveList.h"
#include "../Private/Graph/Curves/AnimationGraphCurveRow.h"
#include "../Private/Graph/Curves/AnimationGraphCurveState.h"
#include "../Private/Graph/Curves/AnimationGraphCurvesPanel.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewCurves.h"
#include "AnimationGraphTargetTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/CurveSet.h>
#include <Base/Types.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Filtering/FilterBar.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/ListView.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 그래프 창의 Curves 탭 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 27.6절). 캐릭터의
// 클립은 커브 m0을 늘 ClipWeight로 낸다. 메시에는 morph 커브 Smile과 머티리얼 커브 Tint가 있고,
// LOD에 morph m0과 m1이 있다. 스켈레톤의 문서에는 morph 커브 Blink가 있다.
namespace rocks::editor::animation_graph_editor_test_support {

struct CurvesBench : TargetBench {
    static constexpr float ClipWeight = 0.75f;
    // 끌기로 보는 거리(5px)를 넘긴다.
    static constexpr float DragStart = 8.0f;
    static constexpr float DragLength = 60.0f;

    // LOD에 morph가 없는 메시로 바꾼다. m0은 클립에만 있다.
    bool LoadBareMesh() noexcept {
        const auto bare = MakeLoadedMesh();
        if (!bare) {
            return false;
        }

        // 방금 만든 자료라 아직 아무도 읽지 않는다.
        for (SkinnedMeshLodInfo& lod : const_cast<SkinnedMeshShared&>(*bare).lods) {
            lod.morphTargets.Clear();
            lod.morphDriven.Clear();
        }

        return With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, bare).IsOk();
               }) &&
               Step() && Step();
    }

    // 클립을 재생하는 창의 Curves 탭을 보인다.
    bool OpenCurves() noexcept {
        return ready && MarkSkeleton() && OpenPlaying() && OpenCurvesTab();
    }

    // 스켈레톤의 문서에 커브 Blink를 적는다.
    bool MarkSkeleton() noexcept {
        return assets.Change<Skeleton>(assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            SkeletonCurveInfo curve(skeleton.curves.GetAllocator());
            curve.name = DocumentName("Blink");
            curve.isMorphTarget = true;
            return skeleton.curves.TryPushBack(Move(curve)).IsOk();
        }) && assets.Save(SkeletonId);
    }

    bool OpenCurvesTab() noexcept {
        return content.docks->OpenTab(AnimationGraphEditorCurvesTab) && Settle() && Step();
    }

    AnimationGraphCurvesPanel& Panel() const noexcept {
        return *graphWindow->Curves();
    }

    AnimationGraphCurveList& Lines() const noexcept {
        return *Panel().List();
    }

    Name DocumentName(StringView text) noexcept {
        auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 걸러진 것도 준다. 없으면 null이다.
    const AnimationGraphCurve* Curve(StringView name) noexcept {
        return Panel().State().Find(DocumentName(name));
    }

    // 보이는 줄이다. 없으면 null이다.
    AnimationGraphCurveRow* Row(StringView name) noexcept {
        return Lines().FindRow(DocumentName(name));
    }

    // 목록의 줄이 차례대로 names인지다.
    template <usize Count>
    bool Lists(const StringView (&names)[Count]) noexcept {
        if (Lines().RootCount() != Count) {
            return false;
        }

        for (uint32 index = 0; index < Count; ++index) {
            const AnimationGraphCurve* const curve = Lines().CurveOf(Lines().RootKey(index));
            if (curve == nullptr || !(curve->text.View() == names[index])) {
                return false;
            }
        }

        return true;
    }

    bool SetFilter(AnimationGraphCurveFilter filter, bool isOn) noexcept {
        return Panel().Filters()->SetFilterEnabled(static_cast<usize>(filter), isOn) && Step();
    }

    // 내지 않는 커브까지 모두 보인다.
    bool ShowAll() noexcept {
        return SetFilter(AnimationGraphCurveFilter::Active, false);
    }

    // 창에서 덮은 값이다.
    Optional<float> Given(StringView name) noexcept {
        return Preview().Curves().Find(DocumentName(name));
    }

    // 창의 캐릭터가 쓰는 값이다. 커브가 없으면 비어 있다.
    Optional<float> Worn(StringView name) noexcept {
        Optional<float> worn;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            const CurveSet* const curves = mesh.PoseView().curves;
            const Name own = meshes.Intern(name);
            if (curves != nullptr && curves->Contains(own)) {
                worn = curves->Get(own, 0.0f);
            }

            return true;
        }));
        return worn;
    }

    // 값 칸에 value를 치고 Enter를 누른 것과 같다.
    bool Enter(StringView name, double value) noexcept {
        AnimationGraphCurveRow* const row = Row(name);
        return row != nullptr &&
               inspector_rows_test_support::Perform(*row->Weight(), ui::AccessibleAction::SetNumber,
                                                    {.number = value}) &&
               Step();
    }

    // Override를 누른다.
    bool Toggle(StringView name) noexcept {
        AnimationGraphCurveRow* const row = Row(name);
        return row != nullptr && inspector_rows_test_support::Press(row->Override()) && Step();
    }

    bool IsChecked(StringView name) noexcept {
        AnimationGraphCurveRow* const row = Row(name);
        return row != nullptr && row->Override()->GetState() == ui::CheckState::Checked;
    }

    // 값 칸이 보이는 값이다. 줄이 없으면 비어 있다.
    Optional<double> ShownWeight(StringView name) noexcept {
        AnimationGraphCurveRow* const row = Row(name);
        return row != nullptr ? Optional<double>(row->Weight()->Value()) : Optional<double>();
    }

    bool Select(StringView name) noexcept {
        const AnimationGraphCurve* const curve = Curve(name);
        return curve != nullptr && Lines().List()->SetItemSelection(curve->key, true).IsOk();
    }

    bool IsSelected(StringView name) noexcept {
        const AnimationGraphCurve* const curve = Curve(name);
        return curve != nullptr && Lines().List()->IsSelected(curve->key);
    }

    bool PressClear() noexcept {
        return inspector_rows_test_support::Press(
            inspector_rows_test_support::Part<ui::Button>(Panel().ClearButton()));
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // at에서 눌러 끌기를 시작하고 값이 움직이게 한다. 놓지 않는다.
    bool StartDrag(Vec2 at) noexcept {
        return screen.Down(at) && screen.MoveTo(at + Vec2{DragStart, 0}) &&
               screen.MoveTo(at + Vec2{DragLength, 0});
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support
