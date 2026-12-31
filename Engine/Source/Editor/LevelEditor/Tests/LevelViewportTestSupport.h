#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Selection/LevelEditorCommands.h"
#include "../Private/Viewport/LevelViewportTracker.h"

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 레벨 viewport 시험이 함께 쓰는 장면이다(Docs/Design/RocksStrata 37.12절 10, 51.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_viewport_test {

using namespace rocks::editor;
using namespace rocks::editor_session_test;

inline constexpr uint64 ViewportPanelLevelId = 3390;
inline constexpr StringView ViewportPanelLevelPath = "/Game/Maps/ViewportPanel";
// 창 배치 시험의 창 크기·프레임 간격이다.
inline constexpr Vec2 ViewportPanelFrameSize{640.0f, 480.0f};
inline constexpr double ViewportPanelFrameSeconds = 1.0 / 60.0;
// 이동 축 손잡이 가운데(gizmo 단위 — 축 시작 20 + 길이 49 + 화살표 절반 10)다.
inline constexpr double ViewportPanelTranslateHandleUnits = 79.0;

// 시험용 Tryout 상태다(시험이 inProgress를 바꾼다).
struct ViewportPanelTryout final : ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    MulticastDelegate<void()>* OnChanged() const noexcept override {
        return changed;
    }

    bool inProgress = false;
    // 있으면 시험이 바뀜을 알린다.
    MulticastDelegate<void()>* changed = nullptr;
};

// origin에서 direction으로 units(gizmo 단위) 떨어진 점의 픽셀이다.
inline Optional<Vec2d> ViewportPanelGizmoPixel(const EditorViewportProjection& projection,
                                               const Vec3d& origin, const Vec3d& direction,
                                               double units, float dpiScale) noexcept {
    const double unitWorld = projection.WorldPerPixel(origin) * EditorViewportGizmoSizeCoefficient *
                             static_cast<double>(dpiScale);
    return projection.WorldToPixel(origin + direction * (units * unitWorld));
}

// 에셋 세션(레벨 하나)과 레벨 세션, 명령 등록부(셋 "EditorViewport"와 F를 묶은 시험용 Play World
// 셋 — Tryout 양보 확인용)다. 소멸: 명령 토큰 → 레벨 세션 → 에셋 세션.
struct ViewportPanelScene {
    explicit ViewportPanelScene(AssetEnv& env) noexcept
        : allocator(env.allocator), base(env, "viewport-panel-project", "viewport-panel-engine"),
          commands(env.allocator), set(env.allocator), play(env.allocator), generic(env.allocator),
          level(env.allocator), views(env.allocator), tracker(env.allocator) {
    }

    ~ViewportPanelScene() {
        levelToken.Reset();
        genericToken.Reset();
        playToken.Reset();
        token.Reset();
        levels.Reset();
    }

    // meshActors면 Static Mesh Actor 타입도 등록한다.
    bool Start(AssetEnv& env, bool meshActors = false) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            (meshActors && !RegisterWorldIntegrationTypes(env.modules)) ||
            !base.Prepare(env, nullptr) || !RegisterLevelAssetHooks(base.hooks) ||
            !base.Open(env) || !MakeLevel(env)) {
            return false;
        }

        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        auto made = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, config);
        if (!made || !DefineEditorViewportCommands(set)) {
            return false;
        }

        levels = Move(made.Value());
        auto registered = commands.RegisterSet(EditorViewportCommandSetName, set);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        if (!play.Add(PlayWorldStopCommand, Invariant("Stop"), Invariant("Stops the test play"),
                      {.primary = EditorViewportFrameSelectedChord, .secondary = {}},
                      Invariant("Test"))) {
            return false;
        }

        auto playRegistered = commands.RegisterSet(PlayWorldCommandSetName, play);
        if (!playRegistered) {
            return false;
        }

        playToken = Move(playRegistered.Value());
        if (!generic.Add(GenericDeleteCommand, Invariant("Delete"), Invariant("Deletes"),
                         {.primary = {.key = input::Key::Delete}, .secondary = {}},
                         Invariant("Test")) ||
            !generic.Add(GenericDuplicateCommand, Invariant("Duplicate"), Invariant("Duplicates"),
                         {.primary = {.key = input::Key::D, .control = true}, .secondary = {}},
                         Invariant("Test")) ||
            !generic.Add(GenericSelectAllCommand, Invariant("Select All"), Invariant("Selects"),
                         {.primary = {.key = input::Key::A, .control = true}, .secondary = {}},
                         Invariant("Test")) ||
            !generic.Add(GenericUndoCommand, Invariant("Undo"), Invariant("Undoes"),
                         {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}},
                         Invariant("Test")) ||
            !generic.Add(GenericRedoCommand, Invariant("Redo"), Invariant("Redoes"),
                         {.primary = {.key = input::Key::Y, .control = true}, .secondary = {}},
                         Invariant("Test")) ||
            !DefineLevelEditorCommands(level)) {
            return false;
        }

        auto levelRegistered = commands.RegisterSet(LevelEditorCommandSetName, level);
        if (!levelRegistered) {
            return false;
        }

        levelToken = Move(levelRegistered.Value());
        auto genericRegistered = commands.RegisterSet(GenericCommandSetName, generic);
        if (!genericRegistered) {
            return false;
        }

        genericToken = Move(genericRegistered.Value());
        return true;
    }

    bool MakeLevel(AssetEnv& env) noexcept {
        auto path = ParseLogicalPath(allocator, ViewportPanelLevelPath);
        auto scope = base.session.BeginWrite();
        return path && scope &&
               NewLevelAsset(allocator, base.session.Packages(), env.types, path.Value(),
                             FixedId(ViewportPanelLevelId)) &&
               base.session.Packages().Save(FixedId(ViewportPanelLevelId), scope.Value().Lock(),
                                            EditorSaveOptions{}) &&
               base.session.Packages().Close(FixedId(ViewportPanelLevelId));
    }

    Allocator& allocator;
    SessionScene base;
    EditorCommands commands;
    ui::CommandSet set;
    ui::CommandSet play;
    ui::CommandSet generic;
    ui::CommandSet level;
    CommandSetToken token;
    CommandSetToken playToken;
    CommandSetToken genericToken;
    CommandSetToken levelToken;
    SceneViewRegistry views;
    LevelViewportTracker tracker;
    UniquePtr<EditorLevelSession> levels;
};

// 위치·크기 비교 허용치다(cm·비).
inline constexpr double ViewportPanelGizmoTolerance = 1.0e-6;

// actor의 루트 컴포넌트다(읽지 못하면 null).
inline ObjectHandle ViewportPanelRoot(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle();
}

// 루트의 world 위치다(읽지 못하면 유한하지 않은 값). 편집은 다음 갱신 때 world 변환에 반영되므로
// 그것부터 한다.
inline Vec3d ViewportPanelWorldLocation(World& world, ObjectHandle root) noexcept {
    world.FlushDeferredEditEffects();
    auto location = world.With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return location ? location.Value() : Vec3d::Splat(platform::PlatformMath::QuietNaN<double>());
}

inline bool ViewportPanelNear(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Abs(left.x - right.x) <= ViewportPanelGizmoTolerance &&
           math::Abs(left.y - right.y) <= ViewportPanelGizmoTolerance &&
           math::Abs(left.z - right.z) <= ViewportPanelGizmoTolerance;
}

} // namespace rocks::level_viewport_test

#endif
