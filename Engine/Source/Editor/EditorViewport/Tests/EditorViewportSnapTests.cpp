#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorViewport.module.generated.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportSettings.generated.h>
#include <EditorViewport/EditorViewportSnap.h>
#include <EditorViewport/EditorViewportSnapCommands.h>
#include <EditorViewport/EditorViewportSnapKeys.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <stdio.h>

// 편집 viewport 스냅 시험이다(Docs/Design/RocksStrata 42.11절): 반올림 경계·음수·유한하지 않은 값,
// 큰 크기 격자, 이동·회전·크기 끌기, 끄는 중 켜고 끄기와 격자 바꾸기, 누르고 있는 키의 네 경우와
// 초점 잃음, 명령, 벗어난 번호, 설정을 쓰고 다시 읽기.

using namespace rocks;

namespace editor_viewport_snap_tests_file {

using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoDrag;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoState;
using editor::EditorViewportProjection;
using editor::EditorViewportRotationGridMode;
using editor::EditorViewportSettings;
using editor::EditorViewportSnap;
using editor::EditorViewportSnapKeys;
using editor::EditorViewportSnapKind;
using editor::EditorViewportSnapping;
using editor::EditorViewportSnapSave;
using editor::EditorViewportSnapTapNanoseconds;
using editor::SnapScaleChange;
using editor::SnapToGrid;
using editor::SnapToIncrement;

namespace {

constexpr IntVec2 SnapTestSize{800, 600};
constexpr double SnapTolerance = 1.0e-6;
constexpr uint32 SnapRegistryTag = 0x534E4150;
constexpr StringView SnapProjectName = "Game";

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) <= SnapTolerance;
}

// 위에서 내려다본 직교 투영이다(픽셀 거리가 곧 cm의 배수다).
EditorViewportProjection TopView() noexcept {
    editor::EditorViewportCamera camera;
    camera.type = editor::EditorViewportType::Top;
    return *EditorViewportProjection::Make(camera, SnapTestSize);
}

// 원점에서 world로 옮긴 점의 픽셀이다.
Vec2d PixelOf(const EditorViewportProjection& projection, const Vec3d& world) noexcept {
    return *projection.WorldToPixel(world);
}

editor::EditorViewportKey KeyOf(input::Key key, bool down) noexcept {
    editor::EditorViewportKey given;
    given.key = key;
    given.down = down;
    return given;
}

// viewport 명령 셋과 스냅 명령을 이은 목록이다.
struct SnapCommandBench {
    SnapCommandBench() noexcept
        : set(allocator), bindings(allocator), list(allocator, set, bindings), snapping(allocator),
          keys(snapping) {
        REQUIRE(editor::DefineEditorViewportCommands(set));
        REQUIRE(editor::MapEditorViewportSnapCommands(list, snapping));
        REQUIRE(editor::MapEditorViewportLevelSnapCommands(list, snapping));
    }

    bool Press(input::Key key, uint64 now,
               EditorViewportGizmoMode mode = EditorViewportGizmoMode::Translate) noexcept {
        return keys.OnKey(KeyOf(key, true), list, mode, now);
    }

    bool Release(input::Key key, uint64 now,
                 EditorViewportGizmoMode mode = EditorViewportGizmoMode::Translate) noexcept {
        return keys.OnKey(KeyOf(key, false), list, mode, now);
    }

    SystemAllocator allocator;
    ui::CommandSet set;
    ui::BindingManager bindings;
    ui::CommandList list;
    EditorViewportSnapping snapping;
    EditorViewportSnapKeys keys;
};

RegistryOptions SnapRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 사용자 층 폴더 root를 쓰는 설정 문맥이다. 두 번 만들면 두 번째가 첫 번째의 파일을 읽는다.
struct SnapConfig {
    explicit SnapConfig(StringView root) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {SnapRegistryTag, 1}, SnapRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        REQUIRE(engine.TryAppendFormat("{}/Engine", root));
        REQUIRE(project.TryAppendFormat("{}/Game", root));
        REQUIRE(user.TryAppendFormat("{}/User", root));
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorViewport::RegisterModuleTypes(registration));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = SnapProjectName;
        options.userDataDir = user.View();
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        context = Move(made.Value());
        REQUIRE(context->Initialize());
        REQUIRE(context->RegisterSettings<EditorViewportSettings>());
        REQUIRE(config::LoadConfigFiles(*context, platform::PhysicalFileSystem()));
        REQUIRE(context->Sync());
    }

    ~SnapConfig() noexcept {
        context = nullptr;
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    StringBuilder<> engine;
    StringBuilder<> project;
    StringBuilder<> user;
    UniquePtr<config::ConfigContext> context;
};

} // namespace

TEST(EditorViewportSnap_Rounding) {
    CHECK(SnapToIncrement(14.0, 10.0) == 10.0);
    CHECK(SnapToIncrement(16.0, 10.0) == 20.0);
    // 정확히 가운데는 0에 가까운 쪽이고, 0에 대해 대칭이다.
    CHECK(SnapToIncrement(15.0, 10.0) == 10.0);
    CHECK(SnapToIncrement(-15.0, 10.0) == -10.0);
    CHECK(SnapToIncrement(-16.0, 10.0) == -20.0);
    CHECK(SnapToIncrement(7.0, 0.0) == 7.0);
    CHECK(SnapToIncrement(7.0, -1.0) == 7.0);
    CHECK(SnapToIncrement(platform::PlatformMath::QuietNaN<double>(), 10.0) == 0.0);

    // 격자점 맞춤은 가운데에서 큰 쪽이다.
    CHECK(SnapToGrid(15.0, 10.0) == 20.0);
    CHECK(SnapToGrid(-15.0, 10.0) == -10.0);
    CHECK(SnapToGrid(7.0, 0.0) == 7.0);
    CHECK(SnapToGrid(Vec3d(4.0, 6.0, -6.0), 10.0) == Vec3d(0.0, 10.0, -10.0));

    // 크기: 격자 0.25는 그대로, 격자 10은 결과가 10배, 20배가 된다.
    CHECK(SnapScaleChange(0.3, 0.25) == 0.25);
    CHECK(SnapScaleChange(9.0, 10.0) == 9.0);
    CHECK(SnapScaleChange(19.0, 10.0) == 19.0);
    CHECK(SnapScaleChange(4.0, 10.0) == 0.0);
}

TEST(EditorViewportSnap_TranslateDrag) {
    const EditorViewportProjection projection = TopView();
    EditorViewportGizmoState state;
    state.mode = EditorViewportGizmoMode::Translate;
    const EditorViewportSnap ten{.location = 10.0};

    EditorViewportGizmoDrag drag;
    const Vec3d grab(20.0, 0.0, 0.0);
    REQUIRE(drag.Begin(projection, state, EditorViewportGizmoPart::TranslateX,
                       PixelOf(projection, grab)));
    const auto at = [&](double x, double y) noexcept {
        return PixelOf(projection, grab + Vec3d(x, y, 0.0));
    };
    CHECK(Near(drag.Update(at(4.0, 0.0), ten).translation.x, 0.0));
    CHECK(Near(drag.Update(at(17.0, 3.0), ten).translation.x, 20.0));
    // 옮긴 자리에서 반 칸을 넘어야 돌아온다.
    CHECK(Near(drag.Update(at(16.0, 0.0), ten).translation.x, 20.0));
    CHECK(Near(drag.Update(at(14.0, 0.0), ten).translation.x, 10.0));
    // 끄는 중에 격자를 바꾸면 지금 자리에서 이어진다.
    const EditorViewportSnap four{.location = 4.0};
    CHECK(Near(drag.Update(at(17.0, 0.0), four).translation.x, 18.0));
    // 끄면 커서를 바로 따라가고, 다시 켜면 옮긴 양을 먼저 맞춘다.
    CHECK(Near(drag.Update(at(17.0, 0.0)).translation.x, 17.0));
    CHECK(Near(drag.Update(at(17.0, 0.0), ten).translation.x, 20.0));
    drag.End();

    // 평면은 두 축을 따로 맞추고 법선 쪽으로는 움직이지 않는다.
    REQUIRE(drag.Begin(projection, state, EditorViewportGizmoPart::TranslateXY,
                       PixelOf(projection, grab)));
    const Vec3d moved = drag.Update(at(26.0, -14.0), ten).translation;
    CHECK(Near(moved.x, 30.0));
    CHECK(Near(moved.y, -10.0));
    CHECK(moved.z == 0.0);
    drag.End();

    // 화면 이동(가운데)도 맞춘다. 새 끌기는 앞 끌기의 걸음을 잇지 않는다.
    REQUIRE(drag.Begin(projection, state, EditorViewportGizmoPart::TranslateScreen,
                       PixelOf(projection, Vec3d())));
    const Vec3d free = drag.Update(PixelOf(projection, Vec3d(-13.0, 8.0, 0.0)), ten).translation;
    CHECK(Near(free.x, -10.0));
    CHECK(Near(free.y, 10.0));
    CHECK(Near(free.z, 0.0));
}

TEST(EditorViewportSnap_RotateDrag) {
    const EditorViewportProjection projection = TopView();
    EditorViewportGizmoState state;
    state.mode = EditorViewportGizmoMode::Rotate;
    const EditorViewportSnap snap{.rotation = math::DegreesToRadians(10.0)};
    EditorViewportGizmoDrag drag;
    REQUIRE(drag.Begin(projection, state, EditorViewportGizmoPart::RotateZ,
                       PixelOf(projection, Vec3d(100.0, 0.0, 0.0))));
    const auto angleAt = [&](double degrees, const EditorViewportSnap& with) noexcept {
        const double radians = math::DegreesToRadians(degrees);
        const Vec3d point(100.0 * math::Cos(radians), 100.0 * math::Sin(radians), 0.0);
        const Vec3d axis =
            drag.Update(PixelOf(projection, point), with).rotation.RotateVector(Vec3d::UnitX());
        return math::RadiansToDegrees(math::Atan2(axis.y, axis.x));
    };
    CHECK(Near(angleAt(4.0, snap), 0.0));
    CHECK(Near(angleAt(27.0, snap), 30.0));
    CHECK(Near(angleAt(-27.0, snap), -30.0));
    CHECK(Near(angleAt(27.0, {}), 27.0));
}

TEST(EditorViewportSnap_ScaleDrag) {
    const EditorViewportProjection projection = TopView();
    EditorViewportGizmoState state;
    state.mode = EditorViewportGizmoMode::Scale;
    EditorViewportGizmoDrag drag;
    const Vec2d start = PixelOf(projection, Vec3d());
    REQUIRE(drag.Begin(projection, state, EditorViewportGizmoPart::ScaleUniform, start));
    const Vec2d pulled = start + Vec2d(30.0, -30.0);
    const double raw = drag.Update(pulled).scale.x;
    REQUIRE(raw > 1.1);
    const Vec3d snapped = drag.Update(pulled, {.scale = 0.25}).scale;
    CHECK(Near(snapped.x, 1.0 + SnapToIncrement(raw - 1.0, 0.25)));
    CHECK(snapped.x == snapped.y && snapped.y == snapped.z);
}

TEST(EditorViewportSnap_GizmoSize) {
    // 축의 크기 비를 두 배로 하면 축 길이(49 단위, 단위마다 1.5픽셀)만큼 끝이 멀어진다. 원점에서
    // 띄운 거리와 화살촉은 그대로다.
    constexpr double AxisPixels = 49.0 * editor::EditorViewportGizmoSizeCoefficient;
    const EditorViewportProjection projection = TopView();
    EditorViewportGizmoState state;
    state.mode = EditorViewportGizmoMode::Translate;
    const auto reach = [&]() noexcept {
        const Vec2d center = PixelOf(projection, Vec3d());
        const Vec2d along = PixelOf(projection, Vec3d::UnitX()) - center;
        const Vec2d unit = along / along.Length();
        double last = 0.0;
        for (double pixels = 1.0; pixels < 400.0; pixels += 1.0) {
            if (editor::HitTestEditorViewportGizmo(projection, state, center + unit * pixels) ==
                EditorViewportGizmoPart::TranslateX) {
                last = pixels;
            }
        }

        return last;
    };
    const double normal = reach();
    REQUIRE(normal > 0.0);
    state.axisScale = 2.0f;
    CHECK(math::Abs(reach() - normal - AxisPixels) <= 1.0);
}

TEST(EditorViewportSnap_HeldKeyTurnsOnWhileHeld) {
    SnapCommandBench bench;
    const auto isOn = [&bench]() noexcept {
        return bench.snapping.IsOn(EditorViewportSnapKind::Surface);
    };
    REQUIRE(!isOn());
    // 길게 누르면 누르는 동안만 켜진다.
    CHECK(bench.Press(input::Key::Z, 1000));
    CHECK(isOn());
    CHECK(bench.Release(input::Key::Z, 1000 + EditorViewportSnapTapNanoseconds));
    CHECK(!isOn());
    // 짧게 누르면 켠 채로 남는다.
    CHECK(bench.Press(input::Key::Z, 5000));
    CHECK(bench.Release(input::Key::Z, 5000 + EditorViewportSnapTapNanoseconds - 1));
    CHECK(isOn());
    // 켜진 것은 길게 누르면 그대로고 짧게 누르면 꺼진다.
    CHECK(bench.Press(input::Key::Z, 9000));
    CHECK(isOn());
    CHECK(bench.Release(input::Key::Z, 9000 + EditorViewportSnapTapNanoseconds));
    CHECK(isOn());
    CHECK(bench.Press(input::Key::Z, 9000));
    CHECK(bench.Release(input::Key::Z, 9001));
    CHECK(!isOn());
}

TEST(EditorViewportSnap_HeldKeyPicksTheGridOfTheMode) {
    SnapCommandBench bench;
    REQUIRE(bench.snapping.Set(EditorViewportSnapKind::Rotation, false));
    // 누른 뒤 모드가 바뀌어도 처음 것을 되돌린다.
    CHECK(bench.Press(input::Key::X, 0, EditorViewportGizmoMode::Rotate));
    CHECK(bench.snapping.IsOn(EditorViewportSnapKind::Rotation));
    CHECK(bench.Release(input::Key::X, EditorViewportSnapTapNanoseconds * 2,
                        EditorViewportGizmoMode::Scale));
    CHECK(!bench.snapping.IsOn(EditorViewportSnapKind::Rotation));
    CHECK(bench.snapping.IsOn(EditorViewportSnapKind::Scale));
    CHECK(bench.snapping.IsOn(EditorViewportSnapKind::Location));

    // 수정키가 있거나 다른 키면 받지 않는다.
    editor::EditorViewportKey key = KeyOf(input::Key::X, true);
    key.modifiers.control = true;
    CHECK(!bench.keys.OnKey(key, bench.list, EditorViewportGizmoMode::Translate, 0));
    CHECK(!bench.Press(input::Key::Y, 0));
    CHECK(!bench.Release(input::Key::X, 0));
    // 초점을 되찾은 뒤 오는 되풀이는 새 누름이 아니다.
    key = KeyOf(input::Key::X, true);
    key.repeat = true;
    CHECK(!bench.keys.OnKey(key, bench.list, EditorViewportGizmoMode::Translate, 0));
}

TEST(EditorViewportSnap_HeldKeyCancel) {
    SnapCommandBench bench;
    CHECK(bench.Press(input::Key::Z, 0));
    CHECK(bench.snapping.IsOn(EditorViewportSnapKind::Surface));
    bench.keys.Cancel();
    CHECK(!bench.snapping.IsOn(EditorViewportSnapKind::Surface));
    // 취소한 키의 뗌은 아무 일도 하지 않는다.
    CHECK(!bench.Release(input::Key::Z, 1));
    CHECK(!bench.snapping.IsOn(EditorViewportSnapKind::Surface));
    // 켜져 있던 것은 취소해도 켜져 있다.
    CHECK(bench.Press(input::Key::X, 0));
    bench.keys.Cancel();
    CHECK(bench.snapping.IsOn(EditorViewportSnapKind::Location));
}

// 정점 스냅의 키는 짧게 눌러도 누르는 동안만 켠다. 정점 스냅이 없는 viewport는 받지 않는다.
TEST(EditorViewportSnap_VertexKeyOnlyWhileHeld) {
    SnapCommandBench bench;
    const auto isOn = [&bench]() noexcept {
        return bench.snapping.IsOn(EditorViewportSnapKind::Vertex);
    };
    CHECK(bench.Press(input::Key::V, 1000) && isOn());
    CHECK(bench.Release(input::Key::V, 1001) && !isOn());
    CHECK(bench.Press(input::Key::V, 1000) && isOn());
    bench.keys.Cancel();
    CHECK(!isOn());
    // 메뉴로 켠 것은 키를 눌렀다 떼도 그대로다.
    CHECK(bench.list.Execute(editor::EditorViewportVertexSnappingCommand) && isOn());
    CHECK(bench.Press(input::Key::V, 1000) && bench.Release(input::Key::V, 1001) && isOn());

    REQUIRE(bench.list.Unmap(editor::EditorViewportVertexSnappingCommand));
    CHECK(!bench.Press(input::Key::V, 2000));
}

TEST(EditorViewportSnap_Commands) {
    SnapCommandBench bench;
    EditorViewportSnapping& snapping = bench.snapping;
    CHECK(bench.list.IsChecked(editor::EditorViewportLocationGridSnapCommand));
    CHECK(bench.list.Execute(editor::EditorViewportLocationGridSnapCommand));
    CHECK(!bench.list.IsChecked(editor::EditorViewportLocationGridSnapCommand));
    CHECK(snapping.Current().location == 0.0);

    // 격자를 한 칸 바꾸면 그 스냅이 켜진다. 끝에서 멈춘다.
    CHECK(snapping.LocationGrid() == 10.0f);
    CHECK(bench.list.Process({.key = input::Key::RightBracket}, false));
    CHECK(snapping.LocationGrid() == 50.0f);
    CHECK(snapping.IsOn(EditorViewportSnapKind::Location));
    for (int32 count = 0; count < 20; ++count) {
        (void)bench.list.Process({.key = input::Key::LeftBracket}, false);
    }

    CHECK(snapping.LocationGridIndex() == 0);
    CHECK(snapping.LocationGrid() == 1.0f);
    CHECK(bench.list.Process({.key = input::Key::RightBracket, .shift = true}, false));
    CHECK(snapping.RotationGrid() == 15.0f);

    // 면 맞춤을 바꾸면 표면 스냅도 켜진다.
    CHECK(bench.list.Execute(editor::EditorViewportRotateToSurfaceNormalCommand));
    CHECK(!snapping.Values().rotateToSurface);
    CHECK(snapping.IsOn(EditorViewportSnapKind::Surface));

    CHECK(bench.list.Process({.key = input::Key::K, .shift = true, .control = true}, false));
    CHECK(snapping.IsOn(EditorViewportSnapKind::Actor));
}

TEST(EditorViewportSnap_Values) {
    SystemAllocator allocator;
    EditorViewportSnapping snapping(allocator);
    EditorViewportSnap snap = snapping.Current();
    CHECK(snap.location == 10.0);
    CHECK(Near(snap.rotation, math::DegreesToRadians(10.0)));
    CHECK(snap.scale == 0.25);
    CHECK(snap.preserveNonUniformScale);

    // 벗어난 번호는 가까운 끝이다.
    REQUIRE(snapping.SetScaleGridIndex(99));
    CHECK(snapping.ScaleGrid() == 0.03125f);
    REQUIRE(snapping.SetScaleGridIndex(-4));
    CHECK(snapping.ScaleGrid() == 10.0f);
    REQUIRE(snapping.SetRotationGridIndex(EditorViewportRotationGridMode::DivisionsOf360, 3));
    CHECK(snapping.RotationGrid() == 22.5f);

    REQUIRE(snapping.SetSurfaceOffset(-5.0f, EditorViewportSnapSave::Save));
    CHECK(snapping.Values().surfaceOffset == 0.0f);
    REQUIRE(snapping.SetGizmoScale(100.0f, EditorViewportSnapSave::Save));
    CHECK(snapping.GizmoScale() == editor::EditorViewportGizmoMaxScale);

    // 거리가 0이면 Actor 스냅이 꺼지고, 다시 켜면 처음 거리다.
    REQUIRE(snapping.Set(EditorViewportSnapKind::Actor, true));
    REQUIRE(snapping.SetActorSnapScale(0.0f, EditorViewportSnapSave::Save));
    CHECK(!snapping.IsOn(EditorViewportSnapKind::Actor));
    REQUIRE(snapping.Set(EditorViewportSnapKind::Actor, true));
    CHECK(snapping.Values().actorSnapScale == 1.0f);
}

TEST(EditorViewportSnap_SettingsAreSharedAndSaved) {
    char root[96] = {};
    const int count = snprintf(root, sizeof(root), "rocks-viewport-snap-%u",
                               static_cast<unsigned>(platform::CurrentProcessId()));
    REQUIRE(count > 0 && static_cast<usize>(count) < sizeof(root));
    const auto bytes = static_cast<usize>(count);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(platform::MakeDirectoryTree(files, root, bytes));
    {
        SnapConfig config(StringView(root, bytes));
        EditorViewportSnapping first(config.allocator);
        EditorViewportSnapping second(config.allocator);
        REQUIRE(first.Attach(*config.context, files));
        REQUIRE(second.Attach(*config.context, files));
        // 모든 viewport가 같은 값을 본다.
        REQUIRE(first.SetRotationGridIndex(EditorViewportRotationGridMode::DivisionsOf360, 2));
        CHECK(second.RotationGrid() == 11.25f);
        REQUIRE(second.Set(EditorViewportSnapKind::Location, false));
        CHECK(first.Current().location == 0.0);
        // 저장하지 않은 값은 다시 열면 없다.
        REQUIRE(first.Set(EditorViewportSnapKind::Surface, true, EditorViewportSnapSave::Keep));
        CHECK(second.IsOn(EditorViewportSnapKind::Surface));
    }

    {
        SnapConfig config(StringView(root, bytes));
        EditorViewportSnapping again(config.allocator);
        REQUIRE(again.Attach(*config.context, files));
        CHECK(again.RotationGrid() == 11.25f);
        CHECK(again.Values().rotationGridMode == EditorViewportRotationGridMode::DivisionsOf360);
        CHECK(!again.IsOn(EditorViewportSnapKind::Location));
        CHECK(!again.IsOn(EditorViewportSnapKind::Surface));
    }

    CHECK(platform::DeleteDirectoryTree(files, root, bytes));
}

} // namespace editor_viewport_snap_tests_file
