#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <Input/InputEvent.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/Spline/TerrainSplineDrag.h"
#include "TerrainSculptModeTestSupport.h"

// Splines 도구를 켠 지형 편집 모드의 장면이다(Docs/Design/Terrain 8.12.5절). 누름과 키의 시험,
// gizmo와 접선 끌기의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::spline_mode_support {

using namespace sculpt_mode_support;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSpace;
using editor::EditorViewportModifiers;

// 시험 spline의 폭의 반(cm)이다. 한 픽셀이 10 cm라 면이 다른 칸에 닿지 않는다.
inline constexpr float SplineTestWidth = 30.0f;
// 점들의 칸이다. 두 칸은 1400 cm 떨어져 있다.
inline constexpr IntVec2 SplineTestFrom{0, 0};
inline constexpr IntVec2 SplineTestTo{2, 0};
inline constexpr IntVec2 SplineTestCorner{2, 1};
// 점과 segment가 없는 칸과 지형 밖의 칸이다.
inline constexpr IntVec2 SplineTestEmpty{0, 1};
inline constexpr IntVec2 SplineTestOutside{0, 5};
// 자리의 허용 오차(cm)다.
inline constexpr double SplineTestTolerance = 1.0;
inline constexpr EditorViewportModifiers SplineTestControl{.control = true};
inline constexpr EditorViewportModifiers SplineTestShift{.shift = true};

inline bool IsSplineAt(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= SplineTestTolerance;
}

// 화면의 gizmo 방식을 정하는 viewport hook이고, 모드가 바꾼 것을 따르고 센다.
class SplineTestGizmoMode final : public editor::EditorViewportInteraction,
                                  public editor::EditorModeListener {
public:
    bool OnPress(const EditorViewportPointer& pointer) noexcept override {
        (void)pointer;
        return false;
    }

    void OnDrag(const EditorViewportPointer& pointer) noexcept override {
        (void)pointer;
    }

    void OnRelease(const EditorViewportPointer& pointer) noexcept override {
        (void)pointer;
    }

    void OnPressLost() noexcept override {
    }

    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override {
        (void)pointer;
    }

    Optional<EditorViewportGizmoMode> GizmoMode() const noexcept override {
        return mode;
    }

    void OnGizmoModeTaken(EditorModeManager& modes,
                          const Optional<EditorViewportGizmoMode>& taken) noexcept override {
        (void)modes;
        ++(taken ? takes : returns);
        mode = taken ? *taken : EditorViewportGizmoMode::Translate;
    }

    EditorViewportGizmoMode mode = EditorViewportGizmoMode::Translate;
    int32 takes = 0;
    int32 returns = 0;
};

struct SplineModeScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    ~SplineModeScene() {
        // 모드가 끝나며 gizmo 방식을 되돌린다. 그때까지 듣는다.
        modeToken.Reset();
        modes.RemoveListener(gizmo);
        if (view) {
            view->SetInteraction(nullptr);
        }
    }

    bool StartSplines(AssetEnv& env) noexcept {
        if (!StartSculpt(env) || !modes.AddListener(gizmo)) {
            return false;
        }

        view->SetInteraction(&gizmo);
        return Mode()->SetTool(TerrainToolKind::Splines) && Settle();
    }

    // 편집기의 차례로 누르고 뗀다: 모드가 받지 않은 누름은 클릭이 되고, 받지 않은 클릭은 picking의
    // 답(picked)이 온다. 셋 가운데 하나를 받았으면 참이다.
    bool Click(EditorViewportPointer pointer, const EditorViewportModifiers& held = {}) noexcept {
        pointer.modifiers = held;
        bool isTaken = Press(pointer);
        if (isTaken) {
            Release(pointer);
        } else {
            editor::EditorViewportClick click;
            click.pointer = pointer;
            EditorModeCall call(modes);
            isTaken =
                call.Mode()->OnClick(*view, click) || call.Mode()->OnPicked(*view, click, {picked});
        }

        CHECK(Settle());
        return isTaken;
    }

    bool Key(input::Key key, const EditorViewportModifiers& held = {},
             bool repeat = false) noexcept {
        editor::EditorViewportKey pressed;
        pressed.key = key;
        pressed.down = true;
        pressed.repeat = repeat;
        pressed.modifiers = held;
        bool isTaken = false;
        {
            EditorModeCall call(modes);
            isTaken = call.Mode()->OnKey(*view, pressed);
        }

        CHECK(Settle());
        return isTaken;
    }

    // 다음 클릭에 화면의 picking이 찾을 컴포넌트다. null이면 빈 곳이다.
    ObjectHandle picked;

    bool Undo() noexcept {
        return Level().Undo().IsOk() && Settle();
    }

    bool Redo() noexcept {
        return Level().Redo().IsOk() && Settle();
    }

    // --- 지금 레벨의 spline

    Optional<TerrainSplineEdit> Open() noexcept {
        auto opened = TerrainSplineEdit::Open(tools.setup.GetWorld(), Owner(), nullptr);
        CHECK(opened);
        return opened ? Optional<TerrainSplineEdit>(Move(opened.Value()))
                      : Optional<TerrainSplineEdit>();
    }

    TerrainSplineNetwork Network() noexcept {
        TerrainSplineNetwork network;
        const Optional<TerrainSplineEdit> edit = Open();
        CHECK(edit && network.TryCopyFrom(edit->Network()));
        return network;
    }

    bool HasCounts(usize points, usize segments) noexcept {
        const TerrainSplineNetwork network = Network();
        return network.points.Size() == points && network.segments.Size() == segments;
    }

    ObjectHandle Point(uint32 point) noexcept {
        const Optional<TerrainSplineEdit> edit = Open();
        return edit && edit->HasPoint(point) ? edit->PointAt(point) : ObjectHandle{};
    }

    ObjectHandle Segment(uint32 segment) noexcept {
        const Optional<TerrainSplineEdit> edit = Open();
        return edit && edit->HasSegment(segment) ? edit->SegmentAt(segment) : ObjectHandle{};
    }

    Vec3d WorldOf(uint32 point) noexcept {
        const Optional<TerrainSplineEdit> edit = Open();
        const bool hasPoint = edit && edit->HasPoint(point);
        CHECK(hasPoint);
        return hasPoint
                   ? edit->ComponentToWorld().TransformPoint(edit->Network().points[point].location)
                   : Vec3d();
    }

    ObjectHandle Splines() noexcept {
        return TerrainSplinesComponent::Find(tools.setup.GetWorld(), Owner());
    }

    template <class Call>
    auto WithSplines(Call&& call) noexcept {
        return tools.setup.GetWorld().With<TerrainSplinesComponent>(Splines(), call);
    }

    // 고른 것으로 보이는 것이 정확히 chosen인지다.
    template <usize Count>
    bool Shows(const ObjectHandle (&chosen)[Count]) noexcept {
        return ShowsExactly(Span<const ObjectHandle>(chosen, Count));
    }

    bool ShowsNone() noexcept {
        return ShowsExactly({});
    }

    bool ShowsExactly(Span<const ObjectHandle> chosen) noexcept {
        const Optional<TerrainSplineEdit> edit = Open();
        if (!edit) {
            return false;
        }

        usize count = 0;
        bool isSame = true;
        const auto shown = WithSplines([&](TerrainSplinesComponent& component) noexcept {
            const auto check = [&](ObjectHandle object) noexcept {
                bool isWanted = false;
                for (const ObjectHandle wanted : chosen) {
                    isWanted = isWanted || wanted == object;
                }

                isSame = isSame && component.IsSelectedForTool(object) == isWanted;
                count += isWanted ? 1 : 0;
            };
            for (uint32 point = 0; point < edit->Network().points.Size(); ++point) {
                check(edit->PointAt(point));
            }

            for (uint32 segment = 0; segment < edit->Network().segments.Size(); ++segment) {
                check(edit->SegmentAt(segment));
            }
        });
        return shown.IsOk() && isSame && count == chosen.Size();
    }

    // change(edit)로 고쳐 레벨에 쓴다(레벨의 undo 하나). owner가 null이면 대상 지형이다.
    template <class Change>
    bool Edit(const Change& change, ObjectHandle owner = {}) noexcept {
        editor::TransactionScope scope(Level(), "Test Edit");
        World& world = tools.setup.GetWorld();
        auto opened = TerrainSplineEdit::Open(world, owner.IsNull() ? Owner() : owner, nullptr);
        TerrainEditorChangeSink sink(Level(), world);
        if (!opened || !change(opened.Value()) || !sink.BeginOperation()) {
            return false;
        }

        const auto applied = opened.Value().Apply(sink);
        sink.EndOperation();
        return applied.IsOk();
    }

    // 모든 점을 좁힌다. 면이 다른 칸의 누름을 받지 않는다.
    bool Narrow(float width = SplineTestWidth) noexcept {
        return Edit([width](TerrainSplineEdit& edit) noexcept {
                   bool isSet = true;
                   for (uint32 point = 0; point < edit.Network().points.Size(); ++point) {
                       TerrainSplinePointValues values = edit.Network().points[point];
                       values.width = width;
                       values.sideFalloff = 0.0f;
                       isSet = isSet && edit.SetPoint(point, values).IsOk();
                   }

                   return isSet;
               }) &&
               Settle();
    }

    // From과 To의 점을 이은 segment 하나를 놓는다. 끝의 점을 골랐다.
    bool PlaceRoad() noexcept {
        return Click(At(SplineTestFrom), SplineTestControl) && Narrow() &&
               Click(At(SplineTestTo), SplineTestControl) && HasCounts(2, 1);
    }

    // Corner까지 이은 점 셋, segment 둘이다.
    bool PlaceBend() noexcept {
        return PlaceRoad() && Click(At(SplineTestCorner), SplineTestControl) && HasCounts(3, 2);
    }

    // --- 화면

    EditorViewportPointer AtWorld(const Vec3d& world) noexcept {
        EditorViewportPointer pointer;
        const auto projection =
            editor::EditorViewportProjection::Make(view->Navigation().Camera(), view->PixelSize());
        const Optional<Vec2d> pixel =
            projection ? projection->WorldToPixel(world) : Optional<Vec2d>();
        CHECK(pixel);
        pointer.pixel = pixel ? *pixel : Vec2d();
        return pointer;
    }

    EditorViewportPointer AtPoint(uint32 point) noexcept {
        return AtWorld(WorldOf(point));
    }

    // segment의 곡선 가운데다.
    EditorViewportPointer AtSegment(uint32 segment) noexcept {
        Vec3d middle;
        const Optional<TerrainSplineEdit> edit = Open();
        const auto read = WithSplines([&](TerrainSplinesComponent& component) noexcept {
            const auto shape = component.Shape();
            CHECK(shape);
            const Span<const TerrainSplineCurvePoint> points =
                shape ? shape.Value()->SegmentPoints(segment)
                      : Span<const TerrainSplineCurvePoint>();
            CHECK(points.Size() >= 2);
            if (points.Size() >= 2) {
                const usize half = points.Size() / 2;
                middle = points.Size() % 2 == 1
                             ? points[half].center
                             : (points[half - 1].center + points[half].center) * 0.5;
            }
        });
        CHECK(read && edit);
        return AtWorld(edit ? edit->ComponentToWorld().TransformPoint(middle) : middle);
    }

    // 도구의 끌기다. 쓸 수 없는 때면 null이다. 모드는 이것을 gizmo의 대상으로 준다.
    TerrainSplineDrag* SplineDrag() noexcept {
        return Mode()->Tool() == TerrainToolKind::Splines
                   ? static_cast<TerrainSplineDrag*>(Mode()->GizmoTarget())
                   : nullptr;
    }

    SplineTestGizmoMode gizmo;
};

} // namespace rocks::test::terrain_editor::spline_mode_support

#endif // ROCKS_WITH_EDITOR_DATA
