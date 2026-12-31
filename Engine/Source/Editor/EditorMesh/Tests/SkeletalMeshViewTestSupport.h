#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/Paint/ClothValueTool.h"
#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "../Private/Skeleton/SkeletalMeshViewTool.h"
#include "MeshClothPaintWindowTestSupport.h"
#include "MeshPreviewSectionTestSupport.h"
#include "MeshSkeletonTestSupport.h"
#include "SkeletonPoseTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/TextContext.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonPoseSource.h>
#include <SkeletonView/SkeletonViewLayer.h>

// 스킨 메시 viewport 도구 시험의 공용 재료다(Docs/Design/MeshEditor 17.5절): 시험이 정하는 자세와,
// 그 자세를 읽는 도구를 건 스킨 메시 창.
namespace skeletal_mesh_view_test {

using namespace mesh_preview_section_test;
using editor::BoneDrawMode;
using editor::LocalAxesMode;
using editor::SceneViewElements;
using editor::SkeletalMeshViewTool;
using editor::SkeletonItemKind;
using editor::SkeletonItemRef;
using editor::SkeletonJointElement;
using editor::SkeletonPose;
using editor::SkeletonPoseKey;
using editor::SkeletonViewLayer;
using mesh_cloth_paint_window_test::PaintRig;
using mesh_cloth_paint_window_test::PaintWindowSettings;
using mesh_skeleton_test::SkeletonScene;
using render::RenderDepthGroup;
using skeleton_pose_test::JointSpec;

// 관절의 번호다(PoseSource의 자세).
inline constexpr uint32 RootJoint = 0;
inline constexpr uint32 SpineJoint = 1;
inline constexpr uint32 HandJoint = 2;
inline constexpr uint32 VirtualJoint = 3;

// 시험이 값을 바꾸는 자세다. 도구가 빌린 뒤에도 시험이 쥔다.
struct FakePose {
    explicit FakePose(Allocator& allocator) noexcept : joints(allocator) {
    }

    Array<JointSpec> joints;
    // 비면 그리는 메시가 없다.
    Optional<SkeletonPoseKey> key{SkeletonPoseKey{.generation = 1, .lod = 0}};
    ErrorCode readError = ErrorCode::None;
};

class FakePoseSource final : public editor::SkeletonPoseSource {
public:
    explicit FakePoseSource(const FakePose& pose) noexcept : pose_(pose) {
    }

    Result<void> Read(SkeletonPose& out) const noexcept override {
        out.Clear();
        if (pose_.readError != ErrorCode::None) {
            return Result<void>::Failure(pose_.readError);
        }

        if (!pose_.key.HasValue()) {
            return Result<void>::Success();
        }

        return skeleton_pose_test::FillPose(pose_.joints.View(), pose_.key.Value(), out)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

private:
    const FakePose& pose_;
};

// 부른 것을 세는 칠하기 도구 대역이다.
class CountingPaint final : public editor::ClothValueTool {
public:
    Optional<float> HoverValue() const noexcept override {
        return value;
    }

    Result<void> DrawElements(const render::ViewDesc&, SceneViewElements&) noexcept override {
        ++draws;
        return Result<void>::Success();
    }

    bool BlocksPicking() const noexcept override {
        return painting;
    }

    bool OnKeyEvent(const ui::KeyEvent&) noexcept override {
        ++keys;
        return painting;
    }

    bool OnPress(const editor::EditorViewportPointer&) noexcept override {
        ++downs;
        return painting;
    }

    void OnDrag(const editor::EditorViewportPointer&) noexcept override {
        ++drags;
    }

    void OnRelease(const editor::EditorViewportPointer&) noexcept override {
        ++ups;
    }

    void OnPressLost() noexcept override {
        ++losses;
    }

    void OnOtherButtonDown(editor::EditorViewportButton) noexcept override {
        ++others;
    }

    void OnHover(const Optional<editor::EditorViewportPointer>&) noexcept override {
        ++hovers;
    }

    void OnMarquee(const editor::EditorViewportMarquee&) noexcept override {
        ++marquees;
    }

    void OnViewFocusLost() noexcept override {
        ++focusLosses;
    }

    bool painting = false;
    Optional<float> value{};
    uint32 draws = 0;
    uint32 keys = 0;
    uint32 downs = 0;
    uint32 drags = 0;
    uint32 ups = 0;
    uint32 losses = 0;
    uint32 others = 0;
    uint32 hovers = 0;
    uint32 marquees = 0;
    uint32 focusLosses = 0;
};

// SkeletonScene의 Body 메시 창에 시험 자세를 읽는 도구를 건 시험대다. 관절은 root (0, 0), spine
// (100, 0), hand (200, 0), 가상 본 "VB hand" (200, 50)이다. 카메라는 위에서 똑바로 내려다보는
// 직교이고 한 픽셀이 1 cm다. rig가 있으면 보기 옵션이 그 설정을 고친다. menus가 있으면 viewport에
// 툴바가 있다. 고른 본의 gizmo는 boneGizmo일 때만 있다: 없으면 그린 선이 모두 본과 소켓의 선이고,
// 고른 본 위의 클릭도 고르기로 간다.
struct ViewBench {
    explicit ViewBench(PaintRig* rig = nullptr, editor::ClothValueTool* paint = nullptr,
                       bool canEditMesh = true, editor::MenuRegistry* menus = nullptr,
                       bool boneGizmo = false) noexcept
        : pose(assets.scene.allocator), out(assets.scene.allocator), paint_(paint),
          canEditMesh_(canEditMesh), boneGizmo_(boneGizmo) {
        Scene& scene = assets.scene;
        if (!assets.ready || !worlds.registered || !FillJoints() || !MakeOptions(rig)) {
            return;
        }

        auto made = UniquePtr<SectionBench>::TryMake(
            scene.allocator, scene, MeshEditorKind::Skeletal, worlds, nullptr, nullptr, menus);
        if (!made || !made.Value()->ready) {
            return;
        }

        screen = Move(made.Value());
        // 창의 도구가 시험 자세를 읽게 한다. 미리보기는 이미 이 도구에 묻는다.
        if (Window().SkeletalViewTool() == nullptr) {
            return;
        }

        Tool().Release();
        ready = LookDown() && Tool().Start(Args()).IsOk();
    }

    ~ViewBench() noexcept {
        screen.Reset();
    }

    bool FillJoints() noexcept {
        Scene& scene = assets.scene;
        const JointSpec joints[] = {
            {.name = scene.Intern("root")},
            {.name = scene.Intern("spine"), .parent = 0, .place = Vec3(100.0f, 0.0f, 0.0f)},
            {.name = scene.Intern("hand"), .parent = 1, .place = Vec3(200.0f, 0.0f, 0.0f)},
            {.name = scene.Intern("VB hand"),
             .parent = 1,
             .place = Vec3(200.0f, 50.0f, 0.0f),
             .isVirtual = true}};
        return pose.joints.TryAppend(joints).IsOk();
    }

    bool MakeOptions(PaintRig* rig) noexcept {
        Allocator& allocator = assets.scene.allocator;
        editor::MeshSettingsServices services{};
        if (rig != nullptr) {
            auto made = UniquePtr<PaintWindowSettings>::TryMake(allocator, *rig);
            if (!made) {
                return false;
            }

            settings = Move(made.Value());
            services = {.settings = &settings->settings,
                        .inspector = &settings->inspector,
                        .modules = settings->modules};
        }

        auto made = SharedPtr<editor::SkeletonViewOptions>::TryMake(
            allocator, allocator, settings ? settings->config : nullptr, services);
        if (!made) {
            return false;
        }

        options = Move(made.Value());
        return true;
    }

    SkeletalMeshViewTool::StartArgs Args() noexcept {
        Scene& scene = assets.scene;
        auto source = UniquePtr<FakePoseSource>::TryMake(scene.allocator, pose);
        return {.document = scene.bodyDoc,
                .commands = &scene.commands,
                .mesh = scene.body,
                .packages = canEditMesh_ ? &scene.assets.session.Packages() : nullptr,
                .viewport = &Viewport(),
                .shaper = scene.shaper,
                .state = Window().Skeleton()->State(),
                .editing = Window().Skeleton()->Editing(),
                .options = options,
                .bones = boneGizmo_ ? Window().Skeleton()->BonePose()
                                    : SharedPtr<editor::SkeletonBonePose>(),
                .source = source ? UniquePtr<editor::SkeletonPoseSource>(Move(source.Value()))
                                 : UniquePtr<editor::SkeletonPoseSource>(),
                .preview = &screen->State(),
                .paint = paint_};
    }

    bool LookDown() noexcept {
        editor::EditorViewportCamera camera;
        camera.type = editor::EditorViewportType::Top;
        camera.ortho.location = Vec3d(0.0, 0.0, 1000.0);
        camera.orthoZoom = editor::EditorViewportOrthoZoomDivisor;
        return Viewport().View().Navigation().SetCamera(camera).IsOk();
    }

    const SharedPtr<MeshEditorWindow>& WindowPtr() noexcept {
        return screen->window->window;
    }

    MeshEditorWindow& Window() noexcept {
        return *WindowPtr();
    }

    SkeletalMeshViewTool& Tool() noexcept {
        return *Window().SkeletalViewTool();
    }

    EditorPreviewViewport& Viewport() noexcept {
        return screen->Viewport();
    }

    editor::SkeletonState& State() noexcept {
        return *Window().Skeleton()->State();
    }

    editor::SkeletonSelection& Selection() noexcept {
        return State().Selection();
    }

    SkeletonItemRef Bone(StringView name) noexcept {
        return assets.Ref(SkeletonItemKind::Bone, name);
    }

    // 소켓 항목의 고르기 id다.
    uint32 SocketElement(SkeletonItemKind kind, StringView name) noexcept {
        return editor::FirstSkeletonSocketElement + assets.Find(State(), kind, name);
    }

    // 고른 것이 items와 같은 차례로 같은지다.
    bool Picked(Span<const SkeletonItemRef> items) noexcept {
        const Span<const SkeletonItemRef> picked = Selection().Items();
        bool same = picked.Size() == items.Size();
        for (usize index = 0; same && index < items.Size(); ++index) {
            same = picked[index] == items[index];
        }

        return same;
    }

    // 한 프레임을 그린다.
    bool Draw() noexcept {
        out.Clear();
        return Tool().DrawElements(render::ViewDesc{}, out).IsOk();
    }

    // 고르기 id가 element인 선의 수다.
    usize LinesOf(uint32 element) const noexcept {
        usize count = 0;
        for (const render::RenderSimpleLine& line : out.Lines(RenderDepthGroup::Foreground)) {
            count += line.hitProxy == element ? 1u : 0u;
        }

        return count;
    }

    usize Lines() const noexcept {
        return out.Lines(RenderDepthGroup::Foreground).Size();
    }

    // 화면에 이름이 text이고 번호가 number인 글이 있는지다.
    bool Names(StringView text, const Optional<uint32>& number) noexcept {
        const Name name = assets.scene.Intern(text);
        for (const editor::ViewportNameLabel& label : Tool().Overlay()->Names()) {
            if (label.name == name && label.number == number) {
                return true;
            }
        }

        return false;
    }

    // point가 보이는 viewport 픽셀이다.
    Vec2d PixelOf(const Vec3d& point) noexcept {
        const editor::EditorViewportView& view = Viewport().View();
        const auto projection =
            editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
        CHECK(projection.HasValue());
        return projection.HasValue() ? projection.Value().WorldToPixel(point).ValueOr(Vec2d())
                                     : Vec2d();
    }

    // 누른 채 떼지 않는 수정키와 함께 누른다.
    void Click(input::MouseButton button = input::MouseButton::Left,
               bool control = false) noexcept {
        if (control) {
            (void)screen->app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
        }

        screen->Click(button);
        if (control) {
            (void)screen->app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
        }
    }

    // 기다리는 클릭에 답한다: 누른 칸이 element다.
    bool Answer(uint32 element) noexcept {
        Allocator& allocator = assets.scene.allocator;
        Array<render::EditorPickRequest> requests(allocator);
        if (!Viewport().CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
            return false;
        }

        Viewport().OnSceneViewDrawn();
        render::EditorPickResult result(allocator);
        result.request = requests[0].request;
        result.origin = requests[0].point - IntVec2(AnswerSide / 2, AnswerSide / 2);
        result.size = IntVec2(AnswerSide, AnswerSide);
        for (usize index = 0; index < static_cast<usize>(AnswerSide * AnswerSide); ++index) {
            if (!result.instances.TryPushBack(render::RenderInstanceId{}) ||
                !result.elements.TryPushBack(index == AnswerCenter ? element : 0)) {
                return false;
            }
        }

        Viewport().OnEditorPickResult(result);
        return true;
    }

    // 눌러서 element가 답인 클릭 하나다.
    bool Pick(uint32 element, input::MouseButton button = input::MouseButton::Left,
              bool control = false) noexcept {
        if (!Draw()) {
            return false;
        }

        Click(button, control);
        return Answer(element);
    }

    SkeletonScene assets;
    PreviewWorlds worlds;
    FakePose pose;
    UniquePtr<PaintWindowSettings> settings;
    SharedPtr<editor::SkeletonViewOptions> options;
    UniquePtr<SectionBench> screen;
    SceneViewElements out;
    bool ready = false;

private:
    editor::ClothValueTool* paint_ = nullptr;
    bool canEditMesh_ = true;
    bool boneGizmo_ = false;
};

} // namespace skeletal_mesh_view_test

#endif // ROCKS_WITH_EDITOR_DATA
