#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonDetailsPanel.h"
#include "../Private/Skeleton/SkeletonSocketRows.h"
#include "SkeletonSocketEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Overlay.h>

// 고른 소켓의 Details 시험이다(Docs/Design/MeshEditor 17.8절 1–3): 고른 것에 따른 행, 이름·부모·값
// 고치기, 칸 끌기의 미리 보기, 읽기 전용, 늦게 온 확정.
namespace skeleton_details_panel_tests_file {

using namespace skeleton_socket_edit_test;
using editor::SkeletonDetailsPanel;
using editor::SkeletonSocketRow;
using editor::SkeletonSocketRows;
using editor::SocketField;

namespace {

constexpr Vec2 DetailsWindow{500, 900};

// EditBench의 소켓을 보이는 패널을 창에 붙인 시험대다.
struct DetailsBench : EditBench {
    DetailsBench() noexcept : app(assets.scene.allocator) {
        Scene& scene = assets.scene;
        Allocator& allocator = scene.allocator;
        app.SetClock(clock.Function());
        const bool started = ready;
        ready = false;
        auto madeEditing = SharedPtr<SkeletonEditing>::TryMake(allocator, allocator);
        auto madePanel = SharedPtr<SkeletonDetailsPanel>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!started || !madeEditing || !madePanel || !root) {
            return;
        }

        shared = Move(madeEditing.Value());
        panel = Move(madePanel.Value());
        ready = shared
                    ->Start({.document = scene.bodyDoc,
                             .packages = &scene.assets.session.Packages(),
                             .mesh = scene.body,
                             .state = state,
                             .window = &window,
                             .platform = {.readClipboardText = &ReadTestClipboard,
                                          .writeClipboardText = &WriteTestClipboard}})
                    .IsOk() &&
                panel
                    ->Initialize({.state = state,
                                  .editing = shared,
                                  .shaper = scene.shaper,
                                  .platform = {.readClipboardText = &ReadTestClipboard,
                                               .writeClipboardText = &WriteTestClipboard}})
                    .IsOk() &&
                root.Value()->TryAddChild(panel).IsOk();
        if (ready) {
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~DetailsBench() noexcept {
        if (panel) {
            panel->Disconnect();
        }

        app.SetRoot({});
        app.Shutdown();
        panel.Reset();
        if (shared) {
            shared->Release();
        }
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 3; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(DetailsWindow, {}), SectionTestDpi));
        }
    }

    SkeletonSocketRows& Rows() noexcept {
        return *panel->Rows();
    }

    // 소켓 하나를 고르고 칸이 만들어질 때까지 그린다.
    bool Show(SkeletonItemKind kind, StringView name) noexcept {
        const bool picked = Pick(kind, name);
        Frames();
        return picked && panel->IsGridShown() && Rows().Sockets().Size() == 1;
    }

    bool ShowMany(Span<const SkeletonItemRef> items) noexcept {
        const bool picked = Pick(items);
        Frames();
        return picked;
    }

    bool Describe(SkeletonSocketRow row, ui::PropertyGridItem& item) noexcept {
        return Rows().Describe(SkeletonSocketRows::KeyOf(row), item);
    }

    ui::EditableText& NameEditor() noexcept {
        return Rows().TextBox(SkeletonSocketRow::Name)->Editor();
    }

    // 이름 칸에 text를 치고 초점을 옮긴다.
    void TypeName(StringView text) noexcept {
        ui::EditableText& editor = NameEditor();
        editor.OnFocusReceived(SectionTestUser);
        CHECK(editor.SetText(text));
        editor.OnFocusLost(SectionTestUser);
    }

    // 지금 부모로 보이는 이름이다.
    StringView ShownBone() noexcept {
        const auto box = Rows().BoneBox();
        const int32 selected = box->Combo()->SelectedIndex();
        return selected >= 0 ? box->OptionAt(static_cast<usize>(selected)) : StringView();
    }

    bool PickBone(StringView name) noexcept {
        const auto box = Rows().BoneBox();
        for (usize index = 0; index < box->OptionCount(); ++index) {
            if (box->OptionAt(index) == name) {
                return box->Combo()
                    ->Select(static_cast<int32>(index), ui::SelectionCause::Pointer)
                    .IsOk();
            }
        }

        return false;
    }

    // --- 끌기 ---

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Send(ui::PointerEventType type, Vec2 delta = {}) noexcept {
        ui::PointerEvent event{
            .type = type, .position = grabbed, .button = input::MouseButton::Left};
        event.delta = delta;
        event.hasDelta = delta != Vec2{};
        CHECK(app.RoutePointer(event));
    }

    // spin의 끌기를 시작한다. 값은 아직 그대로다.
    bool Grab(const ui::SpinBox& spin) noexcept {
        grabbed = CenterOf(spin);
        Send(ui::PointerEventType::Down);
        grabbed.x += 20.0f;
        Send(ui::PointerEventType::Move);
        return spin.IsDragging();
    }

    void Pull(float pixels) noexcept {
        Send(ui::PointerEventType::Move, Vec2{pixels, 0.0f});
    }

    void Drop() noexcept {
        Send(ui::PointerEventType::Up);
        Frames();
    }

    bool PlaceIs(SkeletonItemKind kind, StringView name, const Vec3d& place) noexcept {
        return Socket(kind, name, [&place](const BoneSocket& socket) noexcept {
            return socket.relativeLocation == place;
        });
    }

    bool SetPlace(StringView name, const Vec3d& place) noexcept {
        const Name wanted = assets.scene.Intern(name);
        const bool edited =
            assets.Edit<SkeletalMesh>(assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
                for (BoneSocket& socket : mesh.sockets) {
                    if (socket.name == wanted) {
                        socket.relativeLocation = place;
                        return true;
                    }
                }

                return false;
            });
        records = UndoCount();
        return edited;
    }

    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<SkeletonEditing> shared;
    SharedPtr<SkeletonDetailsPanel> panel;
    Vec2 grabbed{};
};

} // namespace

// 소켓을 고르지 않았으면 안내 글이고, 고르면 그 소켓의 행이다. 본을 함께 골라도 소켓만 보인다.
TEST(SkeletonDetails_FollowsSelection) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.panel->IsGridShown() && bench.Rows().RootCount() == 0u);
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "hand"));
    CHECK(!bench.panel->IsGridShown());
    REQUIRE(bench.Show(OnSkeleton, "Back"));
    ui::PropertyGridItem item;
    REQUIRE(bench.Rows().RootCount() == 1u && bench.Rows().Describe(bench.Rows().RootKey(0), item));
    CHECK(item.kind == ui::PropertyGridItemKind::Category &&
          ShowsAs(item.displayName.text, "Socket Parameters") &&
          bench.Rows().ChildCount(bench.Rows().RootKey(0)) == editor::SkeletonSocketRowCount);
    CHECK(bench.NameEditor().GetText() == "Back" && !bench.NameEditor().IsReadOnly() &&
          bench.ShownBone() == "spine");
    CHECK(bench.Rows().AnimatedBox()->GetState() == ui::CheckState::Checked);

    const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                     bench.Ref(OnMesh, "Grip")};
    REQUIRE(bench.ShowMany(mixed));
    CHECK(bench.Rows().Sockets().Size() == 1u && bench.NameEditor().GetText() == "Grip" &&
          bench.ShownBone() == "hand");
    bench.state->Selection().Clear();
    CHECK(!bench.panel->IsGridShown());
    bench.Frames();
}

// 여럿이면 같은 값은 그 값, 다른 값은 "Multiple Values"이고 이름과 부모는 고칠 수 없다. 성분 하나를
// 정하면 두 에셋의 고른 소켓이 실행 취소 하나로 바뀐다.
TEST(SkeletonDetails_Many) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SetPlace("Grip", Vec3d(1.0, 2.0, 0.0)));
    const SkeletonItemRef two[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnSkeleton, "Back")};
    REQUIRE(bench.ShowMany(two));
    const auto bone = bench.Rows().TextBox(SkeletonSocketRow::Bone);
    REQUIRE(bone);
    for (ui::EditableText* const editor : {&bench.NameEditor(), &bone->Editor()}) {
        CHECK(editor->GetText().IsEmpty() && ShowsAs(editor->HintText(), "Multiple Values") &&
              editor->IsReadOnly());
    }

    const auto location = bench.Rows().VectorBox(SocketField::Location);
    REQUIRE(location);
    CHECK(!location->Component(0).HasValue() && !location->Component(1).HasValue() &&
          location->Component(2) == Optional<double>(0.0));
    ui::PropertyGridItem item;
    CHECK(bench.Describe(SkeletonSocketRow::Location, item) && item.undetermined &&
          item.differsFromDefault);
    REQUIRE(TypeNumber(*location->Entry(0), "42"));
    CHECK(bench.Recorded("Edit relativeLocation"));
    CHECK(bench.PlaceIs(OnMesh, "Grip", Vec3d(42.0, 2.0, 0.0)) &&
          bench.PlaceIs(OnSkeleton, "Back", Vec3d(42.0, 0.0, 0.0)) &&
          bench.PlaceIs(OnSkeleton, "Grip", Vec3d()));
    CHECK(location->Component(0) == Optional<double>(42.0));
    REQUIRE(bench.Undo());
    CHECK(!location->Component(0).HasValue() &&
          bench.PlaceIs(OnMesh, "Grip", Vec3d(1.0, 2.0, 0.0)));

    // 회전 칸의 차례는 Roll·Pitch·Yaw다.
    const auto rotation = bench.Rows().RotationBox();
    REQUIRE(rotation && TypeNumber(*rotation->Vector()->Entry(ui::RotatorYawComponent), "30"));
    CHECK(bench.Recorded("Edit relativeRotation") &&
          bench.Socket(OnSkeleton, "Back", [](const BoneSocket& socket) noexcept {
              return socket.relativeRotation == Rotator<double>(0.0, 30.0, 0.0);
          }));
}

// 이름은 두 에셋의 규칙으로 살핀다. 쓸 수 없는 이름은 붉게 알리고 확정하면 앞 이름으로 돌아온다.
TEST(SkeletonDetails_Name) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnSkeleton, "Back"));
    ui::EditableText& editor = bench.NameEditor();
    // 붉은 알림은 친 글에만 뜬다(코드가 넣은 글은 바뀜을 알리지 않는다).
    REQUIRE(bench.app.SetFocus(SectionTestUser, editor));
    editor.SelectAllText();
    for (const char letter : StringView("none")) {
        CHECK(bench.app.RouteKey(SectionTestUser,
                                 input::InputEvent::Text(static_cast<uint32>(letter))));
    }

    REQUIRE(editor.GetText() == "none");
    CHECK(bench.Rows().TextBox(SkeletonSocketRow::Name)->HasError());
    editor.OnFocusLost(SectionTestUser);
    CHECK(!bench.Rows().TextBox(SkeletonSocketRow::Name)->HasError() &&
          bench.NameEditor().GetText() == "Back" && bench.Unchanged());

    bench.TypeName("Handle");
    CHECK(bench.Recorded("Rename Socket") && bench.Picked(OnSkeleton, "Handle"));
    bench.Frames();
    CHECK(bench.NameEditor().GetText() == "Handle");
    // 대소문자만 바꿔도 보이는 글이 따라간다.
    bench.TypeName("HANDLE");
    bench.Frames();
    CHECK(bench.Recorded("Rename Socket") && bench.NameEditor().GetText() == "HANDLE");
    // 손대지 않은 확정은 아무것도 쓰지 않는다.
    bench.TypeName("HANDLE");
    CHECK(bench.Unchanged());
    // 밖에서 되돌려도 따라간다.
    REQUIRE(bench.Undo());
    bench.Frames();
    CHECK(bench.NameEditor().GetText() == "Handle");
    bench.TypeName("Handle");
    CHECK(bench.Unchanged());
}

// 부모는 그 소켓의 에셋에 있는 본에서 고르고 상대 변환은 그대로다. 에셋에 없는 부모도 이름이
// 보인다.
TEST(SkeletonDetails_Bone) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SetPlace("Grip", Vec3d(1.0, 2.0, 3.0)) &&
            bench.Show(OnMesh, "Grip"));
    CHECK(!bench.PickBone("tail") && bench.PickBone("spine"));
    CHECK(bench.Recorded("Re-parent Socket") && bench.IsOn(OnMesh, "Grip", "spine") &&
          bench.PlaceIs(OnMesh, "Grip", Vec3d(1.0, 2.0, 3.0)));
    // 같은 부모를 다시 고르면 쓰지 않는다.
    CHECK(bench.PickBone("spine") && bench.Unchanged());

    REQUIRE(bench.assets.Edit<SkeletalMesh>(
        bench.assets.scene.body, [&bench](SkeletalMesh& mesh) noexcept {
            mesh.sockets[0].boneName = bench.assets.scene.Intern("lost");
            return true;
        }));
    bench.Frames();
    CHECK(bench.ShownBone() == "lost" && bench.Rows().BoneBox()->OptionCount() > 1u);
    bench.records = bench.UndoCount();
    CHECK(bench.PickBone("hand") && bench.Recorded("Re-parent Socket") &&
          bench.IsOn(OnMesh, "Grip", "hand"));
    // 없는 이름은 더 고를 수 없다.
    CHECK(bench.ShownBone() == "hand" && !bench.PickBone("lost"));

    // 목록을 만든 뒤에 고칠 수 없게 되었으면 알리고 부모를 그대로 보인다.
    bench.assets.scene.bodyDoc->SetReadOnly(true);
    WarningCapture warnings;
    CHECK(bench.PickBone("root") && warnings.Take() == 1u && bench.Unchanged() &&
          bench.ShownBone() == "hand");
    bench.assets.scene.bodyDoc->SetReadOnly(false);
}

// 화면이 자릿수를 줄여 보이는 값은 칸에 들어갔다 나와도 그대로다.
TEST(SkeletonDetails_UntouchedValueStays) {
    DetailsBench bench;
    const Vec3d exact(1.0 / 3.0, 2.0, 3.0);
    REQUIRE(bench.ready && bench.SetPlace("Grip", exact) && bench.Show(OnMesh, "Grip"));
    ui::SpinBox* const spin = bench.Rows().VectorBox(SocketField::Location)->Entry(0)->Spin();
    REQUIRE(spin != nullptr);
    CHECK(bench.app.SetFocus(SectionTestUser, *spin));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(spin->IsEditing());
    CHECK(bench.app.SetFocus(SectionTestUser, SharedPtr<ui::Element>{}));
    CHECK(!spin->IsEditing() && bench.Unchanged() && bench.PlaceIs(OnMesh, "Grip", exact));
}

// 칸을 끄는 동안에는 화면만 바뀌고 놓을 때 한 번 쓴다.
TEST(SkeletonDetails_DragPreviews) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
    ui::SpinBox* const spin = bench.Rows().VectorBox(SocketField::Location)->Entry(0)->Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin));
    CHECK(bench.Rows().IsDragging() && !bench.state->Preview().HasValue());
    bench.Pull(40.0f);
    const double pulled = spin->Value();
    REQUIRE(bench.state->Preview().HasValue() && pulled != 0.0);
    const uint32 grip = bench.assets.Find(*bench.state, OnMesh, "Grip");
    CHECK(bench.state->Model().Items()[grip].place.location == Vec3d(pulled, 0.0, 0.0));
    CHECK(bench.Unchanged() && bench.PlaceIs(OnMesh, "Grip", Vec3d()));
    // 다시 그려도 끄는 값이 남는다.
    bench.Frames();
    bench.Pull(40.0f);
    CHECK(spin->Value() != pulled);
    bench.Drop();
    CHECK(bench.Recorded("Edit relativeLocation") && !bench.state->Preview().HasValue() &&
          !bench.Rows().IsDragging());
    CHECK(bench.PlaceIs(OnMesh, "Grip", Vec3d(spin->Value(), 0.0, 0.0)) && spin->Value() != 0.0);

    // 회전도 같은 길이다. Esc는 끌기 전 값으로 되돌린다.
    ui::SpinBox* const yaw =
        bench.Rows().RotationBox()->Vector()->Entry(ui::RotatorYawComponent)->Spin();
    REQUIRE(yaw != nullptr && bench.Grab(*yaw));
    bench.Pull(40.0f);
    REQUIRE(bench.state->Preview().HasValue());
    CHECK(bench.app.SetFocus(SectionTestUser, *yaw));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Escape)));
    bench.Drop();
    CHECK(bench.Unchanged() && !bench.state->Preview().HasValue() && yaw->Value() == 0.0);
}

// 끄는 중에 에셋이 바뀌거나 다른 것을 고르면 끄던 값은 버려진다.
TEST(SkeletonDetails_DragInterrupted) {
    for (const bool reselects : {false, true}) {
        DetailsBench bench;
        REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
        ui::SpinBox* const spin = bench.Rows().VectorBox(SocketField::Location)->Entry(0)->Spin();
        REQUIRE(spin != nullptr && bench.Grab(*spin));
        bench.Pull(40.0f);
        REQUIRE(bench.state->Preview().HasValue());
        if (reselects) {
            REQUIRE(bench.Pick(OnSkeleton, "Back"));
        } else {
            REQUIRE(bench.SetPlace("Grip", Vec3d(5.0, 6.0, 7.0)));
        }

        CHECK(!bench.state->Preview().HasValue() && !bench.Rows().IsDragging());
        // 칸이 새로 만들어지기 전에 온 끌기의 끝도 아무것도 쓰지 않는다.
        bench.Send(ui::PointerEventType::Up);
        bench.Frames();
        CHECK(bench.Unchanged() && !bench.state->Preview().HasValue());
        CHECK(bench.PlaceIs(OnMesh, "Grip", reselects ? Vec3d() : Vec3d(5.0, 6.0, 7.0)) &&
              bench.PlaceIs(OnSkeleton, "Back", Vec3d()));
        if (!reselects) {
            CHECK(bench.Rows().VectorBox(SocketField::Location)->Component(0) ==
                  Optional<double>(5.0));
        }
    }
}

// 칸을 잡고 아직 움직이지 않은 사이에 에셋이 바뀌어도 그 값을 덮어쓰지 않는다.
TEST(SkeletonDetails_DragSeesEarlyChange) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
    ui::SpinBox* const spin = bench.Rows().VectorBox(SocketField::Location)->Entry(0)->Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin) && !bench.state->Preview().HasValue());
    REQUIRE(bench.SetPlace("Grip", Vec3d(5.0, 6.0, 7.0)));
    CHECK(!bench.Rows().IsDragging());
    bench.Pull(40.0f);
    CHECK(!bench.state->Preview().HasValue());
    bench.Drop();
    CHECK(bench.Unchanged() && bench.PlaceIs(OnMesh, "Grip", Vec3d(5.0, 6.0, 7.0)) &&
          bench.Rows().VectorBox(SocketField::Location)->Component(0) == Optional<double>(5.0));
}

// 끄는 중의 화살표 키는 끄는 값을 한 단계 옮길 뿐 끌기를 끝내지 않는다.
TEST(SkeletonDetails_ArrowWhileDragging) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
    ui::SpinBox* const spin = bench.Rows().VectorBox(SocketField::Location)->Entry(0)->Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin));
    bench.Pull(40.0f);
    const double pulled = spin->Value();
    CHECK(bench.app.SetFocus(SectionTestUser, *spin));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(spin->Value() > pulled && bench.Rows().IsDragging() && bench.Unchanged());
    const double stepped = spin->Value();
    bench.Pull(40.0f);
    CHECK(spin->Value() > stepped);
    bench.Drop();
    CHECK(bench.Recorded("Edit relativeLocation") &&
          bench.PlaceIs(OnMesh, "Grip", Vec3d(spin->Value(), 0.0, 0.0)));
}

// 값을 치다가 다른 소켓을 고르면 확정은 치던 칸이 보이던 소켓의 것이다.
TEST(SkeletonDetails_LateCommit) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
    const auto name = bench.Rows().TextBox(SkeletonSocketRow::Name);
    name->Editor().OnFocusReceived(SectionTestUser);
    REQUIRE(name->Editor().SetText("Handle") && bench.Pick(OnSkeleton, "Back"));
    name->Editor().OnFocusLost(SectionTestUser);
    const StringView handle[] = {"Handle"};
    CHECK(bench.Recorded("Rename Socket") && bench.Names(OnMesh, handle) &&
          bench.Picked(OnSkeleton, "Back"));
    bench.Frames();

    // 치던 소켓이 새로 고른 것 가운데 있으면 고른 채로 남는다.
    const auto back = bench.Rows().TextBox(SkeletonSocketRow::Name);
    back->Editor().OnFocusReceived(SectionTestUser);
    const SkeletonItemRef both[] = {bench.Ref(OnSkeleton, "Back"), bench.Ref(OnMesh, "Handle")};
    REQUIRE(back->Editor().SetText("Rear") && bench.Pick(both));
    back->Editor().OnFocusLost(SectionTestUser);
    const Span<const SkeletonItemRef> kept = bench.state->Selection().Items();
    CHECK(bench.Recorded("Rename Socket") && kept.Size() == 2u &&
          kept[0] == bench.Ref(OnSkeleton, "Rear") && kept[1] == both[1]);
    REQUIRE(bench.Undo() && bench.Show(OnSkeleton, "Back"));

    const auto location = bench.Rows().VectorBox(SocketField::Location);
    ui::SpinBox* const spin = location->Entry(1)->Spin();
    CHECK(bench.app.SetFocus(SectionTestUser, *spin));
    CHECK(bench.app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(spin->Editor() != nullptr && spin->Editor()->SetText("8") &&
            bench.Pick(OnMesh, "Handle"));
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(bench.Recorded("Edit relativeLocation") &&
          bench.PlaceIs(OnSkeleton, "Back", Vec3d(0.0, 8.0, 0.0)) &&
          bench.PlaceIs(OnMesh, "Handle", Vec3d()));
}

// 되돌리기 화살표는 변환과 Force Always Animated에 있고, 고칠 수 없는 에셋의 소켓이 있으면 행이
// 꺼진다.
TEST(SkeletonDetails_ResetAndReadOnly) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.SetPlace("Grip", Vec3d(1.0, 2.0, 3.0)));
    const SkeletonItemRef two[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnSkeleton, "Back")};
    REQUIRE(bench.ShowMany(two));
    ui::PropertyGridItem item;
    for (const SkeletonSocketRow row :
         {SkeletonSocketRow::Name, SkeletonSocketRow::Bone, SkeletonSocketRow::Rotation,
          SkeletonSocketRow::Scale, SkeletonSocketRow::AlwaysAnimated}) {
        CHECK(bench.Describe(row, item) && !item.differsFromDefault && item.enabled);
    }

    CHECK(bench.Describe(SkeletonSocketRow::Location, item) && item.differsFromDefault);
    bench.Rows().OnResetToDefault(SkeletonSocketRows::KeyOf(SkeletonSocketRow::Location));
    CHECK(bench.Recorded("Edit relativeLocation") && bench.PlaceIs(OnMesh, "Grip", Vec3d()));

    const auto animated = bench.Rows().AnimatedBox();
    const Vec2 at = DetailsBench::CenterOf(*animated);
    for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
        CHECK(bench.app.RoutePointer(
            {.type = type, .position = at, .button = input::MouseButton::Left}));
    }

    const auto stopped = [](const BoneSocket& socket) noexcept {
        return !socket.forceAlwaysAnimated;
    };
    CHECK(bench.Recorded("Edit forceAlwaysAnimated") && bench.Socket(OnMesh, "Grip", stopped) &&
          bench.Socket(OnSkeleton, "Back", stopped) &&
          bench.Describe(SkeletonSocketRow::AlwaysAnimated, item) && item.differsFromDefault);
    // 모델에 없는 값이지만 되돌리면 칸이 따라간다.
    REQUIRE(bench.Undo());
    CHECK(animated->GetState() == ui::CheckState::Checked &&
          bench.Describe(SkeletonSocketRow::AlwaysAnimated, item) && !item.differsFromDefault);
    REQUIRE(bench.assets.Redo());
    bench.records = bench.UndoCount();
    CHECK(animated->GetState() == ui::CheckState::Unchecked);
    bench.Rows().OnResetToDefault(SkeletonSocketRows::KeyOf(SkeletonSocketRow::AlwaysAnimated));
    CHECK(bench.Recorded("Edit forceAlwaysAnimated") && !bench.Socket(OnMesh, "Grip", stopped));

    bench.assets.scene.bodyDoc->SetReadOnly(true);
    CHECK(bench.Describe(SkeletonSocketRow::Location, item) && !item.enabled);
    REQUIRE(bench.Show(OnSkeleton, "Back"));
    CHECK(bench.Describe(SkeletonSocketRow::Location, item) && item.enabled);
    bench.assets.scene.bodyDoc->SetReadOnly(false);
}

// 놓은 뒤에는 상태가 바뀌어도, 남은 칸을 써도 아무 일이 없다. 끄던 중이면 미리 보기도 끝난다.
TEST(SkeletonDetails_Disconnect) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.Show(OnMesh, "Grip"));
    const auto location = bench.Rows().VectorBox(SocketField::Location);
    ui::SpinBox* const spin = location->Entry(0)->Spin();
    REQUIRE(spin != nullptr && bench.Grab(*spin));
    bench.Pull(40.0f);
    REQUIRE(bench.state->Preview().HasValue());
    bench.panel->Disconnect();
    CHECK(!bench.state->Preview().HasValue());
    bench.Drop();
    CHECK(bench.Unchanged() && bench.PlaceIs(OnMesh, "Grip", Vec3d()));
    REQUIRE(bench.Pick(OnSkeleton, "Back") && TypeNumber(*location->Entry(2), "3"));
    CHECK(bench.Unchanged());
}

} // namespace skeleton_details_panel_tests_file

#endif
