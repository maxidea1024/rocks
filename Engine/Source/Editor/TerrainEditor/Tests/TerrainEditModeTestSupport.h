#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>
#include <Platform/Thread.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/Overlay.h>

#include "../Private/EditLayers/TerrainEditLayerEntry.h"
#include "../Private/Mode/TerrainEditCommands.h"
#include "../Private/Mode/TerrainEditMode.h"
#include "TerrainToolTestSupport.h"

// 지형 편집 모드를 켠 편집기 장면이다(Docs/Design/Terrain 7.9.8절). 모드, 새 지형 만들기, 패널의
// 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::edit_mode_support {

using namespace tool_support;
using editor::EditorModeBlock;
using editor::EditorModeCall;
using editor::EditorModeManager;
using editor::EditorModeToken;
using editor::EditorViewportButton;
using editor::EditorViewportPointer;
using editor::EditorViewportView;

inline constexpr TextLiteral ModeTestName = Loc("TerrainEditModeTests.Name", "Terrain");
inline constexpr uint64 ModeTestCommandDomain = 0x5445525254455354ull;
inline constexpr Vec2 ModeTestViewport{640.0f, 480.0f};
// 한 픽셀이 10 cm인 위에서 본 화면이다. component 하나가 70픽셀이다.
inline constexpr double ModeTestUnitsPerPixel = 10.0;

// 크기가 다른 파일을 넣을지 물은 것이다. 시험이 답한다: accept를 부르거나 그대로 둔다(Cancel).
struct ImportSizeQuestion {
    int32 count = 0;
    TerrainFileSize file;
    TerrainFileSize terrain;
    Delegate<void()> accept;
};

// Target Layers의 마지막 물음이다. accept를 부르면 사용자가 그렇게 답한 것이다.
struct LayerQuestion {
    int32 removeCount = 0;
    int32 newFillCount = 0;
    int32 fillCount = 0;
    Delegate<void()> remove;
    Delegate<void(const TerrainAutoFillOptions&)> fill;
};

// edit layer 목록의 마지막 물음과 거절이다. accept를 부르면 사용자가 예라고 답한 것이다.
struct EditLayerQuestion {
    int32 askCount = 0;
    int32 kindCount = 0;
    int32 refusalCount = 0;
    Text message;
    Text refusal;
    Delegate<void()> accept;
    // 고른 종류로 부른다.
    Delegate<void(TypeId)> kind;
    // 자리를 물은 수와 layer, 그때의 목록(위부터)이다. 거짓이면 창을 열지 못한 것처럼 답한다.
    int32 placeCount = 0;
    Guid placeLayer{};
    Array<Guid> placeLayers{TerrainAllocator()};
    Delegate<void(const Guid&)> placed;
    bool opensPlace = true;
};

// spline 점을 지우며 두 이웃을 이을지 물은 것이다. answered를 부르면 사용자가 답한 것이다. opens가
// 거짓이면 창을 열지 못한 것처럼 답한다.
struct SplineJoinQuestion {
    int32 count = 0;
    bool opens = true;
    Delegate<void(TerrainSplineJoinAnswer)> answered;
};

// 창 대신 부른 까닭과 물음을 적는다.
class CountingPrompter final : public TerrainEditPrompter {
public:
    CountingPrompter(Array<TerrainEditBlock>& blocks, ImportSizeQuestion& question,
                     LayerQuestion& layers, EditLayerQuestion& editLayers,
                     SplineJoinQuestion& splines) noexcept
        : blocks_(blocks), question_(question), layers_(layers), editLayers_(editLayers),
          splines_(splines) {
    }

    void ShowBlocked(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     TerrainEditBlock block) noexcept override {
        (void)from;
        (void)shaper;
        CHECK(blocks_.TryPushBack(block));
    }

    void AskImportSize(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                       const TerrainFileSize& file, const TerrainFileSize& terrain,
                       Delegate<void()>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        question_ = {
            .count = question_.count + 1, .file = file, .terrain = terrain, .accept = Move(accept)};
    }

    void AskRemoveLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                        Delegate<void()>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        ++layers_.removeCount;
        layers_.remove = Move(accept);
    }

    void AskEditLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      Text&& message, Delegate<void()>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        ++editLayers_.askCount;
        editLayers_.message = Move(message);
        editLayers_.accept = Move(accept);
    }

    void AskEditLayerKind(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                          TypeRegistry& types, Delegate<void(TypeId)>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        (void)types;
        ++editLayers_.kindCount;
        editLayers_.kind = Move(accept);
    }

    bool AskEditLayerPlace(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                           Span<const TerrainEditLayerEntry> layers, const Guid& layer,
                           Delegate<void(const Guid&)>&& placed) noexcept override {
        (void)from;
        (void)shaper;
        ++editLayers_.placeCount;
        editLayers_.placeLayer = layer;
        editLayers_.placeLayers.Clear();
        for (const TerrainEditLayerEntry& entry : layers) {
            CHECK(editLayers_.placeLayers.TryPushBack(entry.layer));
        }

        if (editLayers_.opensPlace) {
            editLayers_.placed = Move(placed);
        }

        return editLayers_.opensPlace;
    }

    bool
    AskJoinSplineNeighbors(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                           Delegate<void(TerrainSplineJoinAnswer)>&& answered) noexcept override {
        (void)from;
        (void)shaper;
        ++splines_.count;
        if (splines_.opens) {
            splines_.answered = Move(answered);
        }

        return splines_.opens;
    }

    void ShowRefusal(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     Text&& message) noexcept override {
        (void)from;
        (void)shaper;
        ++editLayers_.refusalCount;
        editLayers_.refusal = Move(message);
    }

    void AskAutoFill(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     StringView folder,
                     Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        CHECK(!folder.IsEmpty());
        ++layers_.fillCount;
        layers_.fill = Move(accept);
    }

    void
    AskFillNewLayers(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     StringView folder,
                     Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept override {
        (void)from;
        (void)shaper;
        CHECK(!folder.IsEmpty());
        ++layers_.newFillCount;
        layers_.fill = Move(accept);
    }

private:
    Array<TerrainEditBlock>& blocks_;
    ImportSizeQuestion& question_;
    LayerQuestion& layers_;
    EditLayerQuestion& editLayers_;
    SplineJoinQuestion& splines_;
};

// 시험이 쓰는 클립보드다. 진짜 클립보드는 건드리지 않는다. 비어 있으면 글자가 없는 것이다.
inline String& ModeTestClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

inline Result<void> ReadModeTestClipboard(String& output) noexcept {
    return ModeTestClipboard().IsEmpty() ? Result<void>::Failure(ErrorCode::NotFound)
                                         : output.TryAssign(ModeTestClipboard().View());
}

// 참이면 다른 앱이 클립보드를 쥔 것처럼 쓰기가 실패한다.
inline bool& IsModeTestClipboardBusy() noexcept {
    static bool isBusy = false;
    return isBusy;
}

inline Result<void> WriteModeTestClipboard(StringView text) noexcept {
    return IsModeTestClipboardBusy() ? Result<void>::Failure(ErrorCode::Busy)
                                     : ModeTestClipboard().TryAssign(text);
}

// 모드 관리자가 다시 그리라고 알린 수다.
class CountingUpdates final : public editor::EditorModeListener {
public:
    void OnUpdateRequested(EditorModeManager& manager) noexcept override {
        (void)manager;
        ++updates;
    }

    int32 updates = 0;
};

// Inspector 대신 요청을 세고 마지막 목록을 적는다.
struct InspectRequests final : editor::EditorWorldSourceListener {
    explicit InspectRequests(Allocator& allocator) noexcept : last(allocator) {
    }

    void OnWorldReleasing(editor::EditorWorldSource&) noexcept override {
    }

    void OnWorldChanged(editor::EditorWorldSource&) noexcept override {
    }

    void OnInspectRequested(editor::EditorWorldSource&,
                            Span<const ObjectHandle> objects) noexcept override {
        ++count;
        last.Clear();
        CHECK(last.TryAppend(objects));
    }

    // 마지막 목록이 순서와 상관없이 expected와 같은지다.
    bool Has(Span<const ObjectHandle> expected) const noexcept {
        if (expected.Size() != last.Size()) {
            return false;
        }

        for (const ObjectHandle object : expected) {
            bool found = false;
            for (const ObjectHandle seen : last) {
                found = found || seen == object;
            }

            if (!found) {
                return false;
            }
        }

        return true;
    }

    int32 count = 0;
    Array<ObjectHandle> last;
};

// 위에서 내려다보는 viewport 하나와 지형 모드를 둔 편집기다.
struct ModeScene {
    explicit ModeScene(AssetEnv& env) noexcept
        : tools(env), app(env.allocator), commandSet(env.allocator), commands(env.allocator),
          modes(env.allocator), blocks(env.allocator) {
        ModeTestClipboard().Clear();
        IsModeTestClipboardBusy() = false;
    }

    ~ModeScene() {
        modeToken.Reset();
        modes.RemoveListener(updates);
        app.SetRoot({});
    }

    bool Start(AssetEnv& env, bool withTerrain = true,
               config::ConfigContext* settings = nullptr) noexcept {
        return tools.Start(env, withTerrain, settings) && MakeView(env.allocator) &&
               MakeCommands() && modes.AddListener(updates).IsOk() && RegisterMode() &&
               modes.Activate(TerrainEditMode::Id).IsOk() && Mode() != nullptr;
    }

    bool MakeView(Allocator& allocator) noexcept {
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, nullptr,
                                                           editor::EditorViewportType::Top);
        if (!root || !made || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        host = root.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host);
        app.BeginFrame();
        if (!app.UpdatePaintCache(ui::Geometry::Root(ModeTestViewport, {}), 1)) {
            return false;
        }

        return SetZoom(ModeTestUnitsPerPixel);
    }

    bool SetZoom(double unitsPerPixel) noexcept {
        editor::EditorViewportCamera camera = view->Navigation().Camera();
        camera.orthoZoom = unitsPerPixel * editor::EditorViewportOrthoZoomDivisor;
        return view->Navigation().SetCamera(camera).IsOk();
    }

    bool MakeCommands() noexcept {
        if (!DefineTerrainEditCommands(commandSet)) {
            return false;
        }

        auto token = commands.RegisterSet(TerrainEditCommandSetName, commandSet);
        if (!token) {
            return false;
        }

        commandsToken = Move(token.Value());
        return true;
    }

    bool RegisterMode() noexcept {
        services.levels = tools.setup.level.levels.Get();
        services.commands = &commands;
        modes.SetServices(Delegate<const editor::PanelServices*()>::CreateLambda(
            [this]() noexcept { return &services; }));
        modes.SetBlockQuery(
            Delegate<EditorModeBlock()>::CreateLambda([this]() noexcept { return block; }));
        const auto make =
            [this](Allocator& allocator) noexcept -> Result<UniquePtr<editor::EditorMode>> {
            using Made = Result<UniquePtr<editor::EditorMode>>;
            auto prompter = UniquePtr<CountingPrompter>::TryMake(
                allocator, blocks, question, layerQuestion, editLayerQuestion, splineQuestion);
            if (!prompter) {
                return Made::Failure(prompter.Error());
            }

            auto mode = UniquePtr<TerrainEditMode>::TryMake(
                allocator, allocator, tools.setup.service, modes, Move(prompter.Value()),
                ui::Platform{.readClipboardText = &ReadModeTestClipboard,
                             .writeClipboardText = &WriteModeTestClipboard});
            return mode ? Made::Success(Move(mode.Value())) : Made::Failure(mode.Error());
        };
        auto token = modes.Register(
            {.id = TerrainEditMode::Id,
             .displayName = Text(ModeTestName),
             .command = Guid{ModeTestCommandDomain, 1},
             .order = TerrainEditMode::Order,
             .make =
                 Delegate<Result<UniquePtr<editor::EditorMode>>(Allocator&)>::CreateLambda(make)});
        if (!token) {
            return false;
        }

        modeToken = Move(token.Value());
        return true;
    }

    TerrainEditMode* Mode() noexcept {
        return static_cast<TerrainEditMode*>(modes.Active());
    }

    // key 칸 가운데를 가리키는 포인터다.
    EditorViewportPointer At(IntVec2 key, Vec2d fraction = Vec2d(0.5, 0.5)) noexcept {
        EditorViewportPointer pointer;
        const auto projection =
            editor::EditorViewportProjection::Make(view->Navigation().Camera(), view->PixelSize());
        const Optional<Vec2d> pixel =
            projection ? projection->WorldToPixel(ToolScene::CellPoint(key, fraction))
                       : Optional<Vec2d>();
        CHECK(pixel);
        pointer.pixel = pixel ? *pixel : Vec2d();
        return pointer;
    }

    bool Press(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnPress(*view, pointer);
    }

    void Drag(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        call.Mode()->OnDrag(*view, pointer);
    }

    void Release(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        call.Mode()->OnRelease(*view, pointer);
    }

    void Hover(const Optional<EditorViewportPointer>& pointer) noexcept {
        EditorModeCall call(modes);
        call.Mode()->OnHover(*view, pointer);
    }

    // 할 일이 있는 동안 프레임을 돌린다. 끝나지 않으면 거짓이다.
    bool Settle() noexcept {
        constexpr int32 MaxFrames = 8;
        for (int32 frame = 0; frame < MaxFrames; ++frame) {
            if (!Mode()->NeedsTick()) {
                return true;
            }

            EditorModeCall call(modes);
            call.Mode()->Tick(*view, 0.0);
        }

        return false;
    }

    // 가져올 파일을 다 읽거나 내보낼 파일을 다 쓰고 할 일이 없어질 때까지 프레임을 돌린다.
    void FinishImport() noexcept {
        while (Mode()->NeedsTick() || Mode()->IsReadingImport()) {
            {
                EditorModeCall call(modes);
                call.Mode()->Tick(*view, 0.0);
            }

            platform::YieldThread();
        }
    }

    bool Select(Span<const ObjectHandle> actors) noexcept {
        auto& selection = tools.setup.level.levels->Document()->Selection();
        return selection.Apply({.mode = editor::SelectionMode::Replace, .handles = actors})
                   .IsOk() &&
               Settle();
    }

    ToolScene tools;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> host;
    SharedPtr<EditorViewportView> view;
    ui::CommandSet commandSet;
    editor::EditorCommands commands;
    editor::CommandSetToken commandsToken;
    editor::PanelServices services;
    CountingUpdates updates;
    EditorModeManager modes;
    EditorModeBlock block = EditorModeBlock::None;
    Array<TerrainEditBlock> blocks;
    ImportSizeQuestion question;
    LayerQuestion layerQuestion;
    EditLayerQuestion editLayerQuestion;
    SplineJoinQuestion splineQuestion;
    EditorModeToken modeToken;
};

} // namespace rocks::test::terrain_editor::edit_mode_support

#endif // ROCKS_WITH_EDITOR_DATA
