#pragma once

// 식생 모드를 켠 편집기 장면이다(Docs/Design/Foliage 11.7절, 11.14절 FL3a4): 진짜 레벨 세션과 에셋
// 세션, 위에서 내려다보는 viewport 하나, 바닥 판 하나, 상자 Actor를 놓는 타입 하나.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Editor/EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../FoliageTools/Tests/FoliageSurfaceTestSupport.h"
#include "../Private/FoliageEditorWorldService.h"
#include "../Private/Mode/FoliageEditCommands.h"
#include "../Private/Mode/FoliageEditorMode.h"
#include "FoliagePaletteTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks::test::foliage_mode_support {

using namespace rocks::test::foliage_surface;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::EditorModeBlock;
using editor::EditorModeCall;
using editor::EditorViewportButton;
using editor::EditorViewportPointer;
using editor::EditorViewportView;
using editor_level_session_test::LevelScene;

inline constexpr uint64 BushAsset = 0x7f90;
inline constexpr StringView BushPath = "/Game/Foliage/Bush";
inline constexpr Vec2 ModeViewport{640.0f, 480.0f};
// 한 픽셀이 2 cm다. 바닥 판은 화면보다 작아 가장자리에는 면이 없다.
inline constexpr double ModeUnitsPerPixel = 2.0;
inline constexpr float ModeBrushSize = 100.0f;
inline constexpr double ModeFrameSeconds = 1.0 / 60.0;

// 시험이 쓰는 모듈의 타입을 등록한다(FoliageModeTestSupport.cpp — 헤더는 모듈 생성 헤더를
// include하지 않는다).
bool RegisterFoliageModeTypes(ModuleRegistration& modules) noexcept;
bool RegisterFoliageModeSettings(FoliageConfig& settings) noexcept;

struct ModeScene {
    explicit ModeScene(AssetEnv& env) noexcept
        : catalog(env.allocator), worldServices(env.allocator), level(env), app(env.allocator),
          commandSet(env.allocator), commands(env.allocator), modes(env.allocator),
          elements(env.allocator) {
        level.extraTypes = &RegisterFoliageModeTypes;
        auto added = catalog.Add("FoliageEditorTests", Span<const WorldSubsystemType>(subsystems));
        REQUIRE(added && settings.isReady && RegisterFoliageModeSettings(settings));
        catalogToken = added.Value();
        REQUIRE(StartLevel(env) && MakeView(env.allocator) && StartMode());
    }

    ~ModeScene() {
        modeToken.Reset();
        serviceToken.Reset();
        app.SetRoot({});
        CHECK(level.levels->Close(true));
        level.levels.Reset();
        catalog.Remove(catalogToken);
    }

    ModeScene(const ModeScene&) = delete;
    ModeScene& operator=(const ModeScene&) = delete;

    World& Current() noexcept {
        return *level.levels->GetWorld();
    }

    editor::WorldDocument& Document() noexcept {
        return *level.levels->Document();
    }

    FoliageWorldSubsystem& Foliage() noexcept {
        return *Current().GetSubsystem<FoliageWorldSubsystem>();
    }

    bool Enter() noexcept {
        return modes.Activate(FoliageEditorMode::Id).IsOk() && Mode() != nullptr;
    }

    // 모드를 켜고 상자 타입을 켠다. 붓 하나에 31개다.
    bool EnterWithBush() noexcept {
        if (!Enter()) {
            return false;
        }

        SoftObjectRef<FoliageType> bush(FoliageAllocator());
        FoliageToolValues values = Mode()->Session().Values();
        values.brushSize = ModeBrushSize;
        values.paintDensity = 1.0f;
        Mode()->Session().SetValues(values);
        return bush.TryAssign(FixedId(BushAsset), StringView()) &&
               foliage_palette::AddToPalette(Current(), Document().History(), bush) && Settle();
    }

    FoliageEditorMode* Mode() noexcept {
        return static_cast<FoliageEditorMode*>(modes.Active());
    }

    // 월드 (x, y)를 가리키는 포인터다.
    EditorViewportPointer At(double x, double y) noexcept {
        EditorViewportPointer pointer;
        const auto projection =
            editor::EditorViewportProjection::Make(view->Navigation().Camera(), view->PixelSize());
        const Optional<Vec2d> pixel =
            projection ? projection->WorldToPixel(Vec3d(x, y, 0.0)) : Optional<Vec2d>();
        CHECK(pixel);
        pointer.pixel = pixel ? *pixel : Vec2d();
        return pointer;
    }

    bool Press(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnPress(*view, pointer);
    }

    void Release(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        call.Mode()->OnRelease(*view, pointer);
    }

    void Hover(const Optional<EditorViewportPointer>& pointer) noexcept {
        EditorModeCall call(modes);
        call.Mode()->OnHover(*view, pointer);
    }

    bool Wheel(const EditorViewportPointer& pointer, float notches) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnWheel(*view, pointer, notches);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, {.key = key, .down = down});
    }

    // 편집기의 한 프레임이다. 모드가 원할 때만 모드의 Tick을 부른다.
    void Frame() noexcept {
        if (Mode() != nullptr && Mode()->NeedsTick()) {
            EditorModeCall call(modes);
            call.Mode()->Tick(*view, ModeFrameSeconds);
        }

        CHECK(Current().UpdateEditorFrame(ModeFrameSeconds));
    }

    // 모드가 할 일이 없어질 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        constexpr int32 MaxFrames = 16;
        for (int32 frame = 0; frame < MaxFrames; ++frame) {
            Frame();
            if (!Mode()->NeedsTick()) {
                return true;
            }
        }

        return false;
    }

    // 놓은 상자의 수다. 타입의 크기를 재는 미리보기는 세지 않는다.
    usize CountBushes() noexcept {
        usize count = 0;
        World& world = Current();
        world.ForEachActorWithPreviews([&](ObjectHandle actor) noexcept {
            const bool isBush = world.With<TriggerBox>(actor, [](TriggerBox&) noexcept {}).IsOk();
            count += isBush && !world.IsEditorPreviewActor(actor) ? 1 : 0;
        });
        return count;
    }

    // 모드가 이번 프레임에 그리는 것이다.
    const editor::SceneViewElements& Draw() noexcept {
        elements.Clear();
        EditorModeCall call(modes);
        CHECK(call.Mode()->AppendElements(*view, elements));
        return elements;
    }

    FoliageConfig settings;
    WorldSubsystemType subsystems[3] = {PhysicsWorldSubsystem::Type(),
                                        TerrainWorldSubsystem::Type(),
                                        FoliageWorldSubsystem::Type()};
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken catalogToken{};
    editor::EditorWorldServices worldServices;
    LevelScene level;
    FoliageEditorWorldService service;
    editor::EditorWorldServiceToken serviceToken;
    ObjectHandle ground;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<EditorViewportView> view;
    ui::CommandSet commandSet;
    editor::EditorCommands commands;
    editor::CommandSetToken commandsToken;
    editor::PanelServices services;
    EditorModeBlock block = EditorModeBlock::None;
    editor::EditorModeManager modes;
    editor::EditorModeToken modeToken;
    editor::SceneViewElements elements;

private:
    bool StartLevel(AssetEnv& env) noexcept {
        auto token = service.Register(worldServices, {});
        if (!token) {
            return false;
        }

        serviceToken = Move(token.Value());
        if (!level.Start(env, &catalog, &settings.fixture.Context(), {}, {}, nullptr,
                         &worldServices) ||
            !MakeBush() || !level.levels->Open(FixedId(editor_level_session_test::MainLevelId))) {
            return false;
        }

        auto scope = Document().History().BeginUnrecorded();
        SpawnParams params;
        params.level = level.levels->Level();
        auto actor = Current().SpawnActor<Actor>(params);
        if (!scope || !actor) {
            return false;
        }

        ground = AddPlateTo(Current(), actor.Value(), 0.0);
        return !ground.IsNull();
    }

    // 상자 Actor를 놓는 타입의 패키지를 만든다. 열린 채 남는다.
    bool MakeBush() noexcept {
        EditorPackageSet& packages = level.base.session.Packages();
        auto path = ParseLogicalPath(level.allocator, BushPath);
        auto scope = level.base.session.BeginWrite();
        if (!path || !scope ||
            !packages.Create(path.Value(), GeneratedType<FoliageTypeActor>::Id(),
                             FixedId(BushAsset))) {
            return false;
        }

        const EditorPackageInfo* const info = packages.Find(FixedId(BushAsset));
        auto asset = info != nullptr ? packages.Registry().FindChild(packages.Access(),
                                                                     info->package, StringView())
                                     : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!asset) {
            return false;
        }

        auto writable =
            packages.Registry().ResolveForWrite<FoliageTypeActor>(packages.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto type = writable.Value().Get();
        if (!type) {
            return false;
        }

        type.Value()->actorClass = ClassRef<Actor>::Of<TriggerBox>();
        type.Value()->density = 1000.0f;
        type.Value()->alignToNormal = false;
        return true;
    }

    bool MakeView(Allocator& allocator) noexcept {
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, nullptr,
                                                           editor::EditorViewportType::Top);
        if (!root || !made || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root.Value());
        app.BeginFrame();
        if (!app.UpdatePaintCache(ui::Geometry::Root(ModeViewport, {}), 1)) {
            return false;
        }

        editor::EditorViewportCamera camera = view->Navigation().Camera();
        camera.orthoZoom = ModeUnitsPerPixel * editor::EditorViewportOrthoZoomDivisor;
        return view->Navigation().SetCamera(camera).IsOk();
    }

    bool StartMode() noexcept {
        if (!DefineFoliageEditCommands(commandSet)) {
            return false;
        }

        auto registered = commands.RegisterSet(FoliageEditCommandSetName, commandSet);
        if (!registered) {
            return false;
        }

        commandsToken = Move(registered.Value());
        services.assets = &level.base.session;
        services.levels = level.levels.Get();
        services.commands = &commands;
        services.settings = &settings.fixture.Context();
        modes.SetServices(Delegate<const editor::PanelServices*()>::CreateLambda(
            [this]() noexcept { return &services; }));
        modes.SetBlockQuery(
            Delegate<EditorModeBlock()>::CreateLambda([this]() noexcept { return block; }));
        auto token = RegisterFoliageEditorMode(modes, service, {});
        if (!token) {
            return false;
        }

        modeToken = Move(token.Value());
        return true;
    }
};

} // namespace rocks::test::foliage_mode_support
#endif
