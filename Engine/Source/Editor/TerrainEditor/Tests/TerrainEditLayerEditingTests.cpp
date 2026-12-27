// edit layer 목록의 값과 명령의 시험이다(Docs/Design/Terrain 8.11.2절 — 에디터 데이터 빌드):
// 명령마다 결과와 undo 하나와 고르는 layer, 이름의 규칙, 할 수 없는 까닭의 글, 알파 끌기, 도구가
// 고치는 대상, 고른 layer에 쓰는 도구, 지형마다 고른 layer, 편집할 수 없는 동안.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Platform/PlatformMath.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/EditLayers/TerrainEditLayerEntry.h"
#include "../Private/EditLayers/TerrainEditLayerList.h"
#include "../Private/EditLayers/TerrainEditLayerText.h"
#include "../Private/Mode/TerrainEditText.h"
#include "TerrainPaintLayersTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::edit_layer_editing_tests_file {

using namespace paint_layers_support;
using panel_support::PanelShowsAs;
using Action = TerrainEditLayerAction;

namespace {

constexpr float EditLayersHalf = 0.5f;
constexpr float EditLayersQuarter = 0.25f;
// spline의 높이와 변조 텍스처다.
constexpr double EditLayersSplineHeight = 10.0;
constexpr StringView EditLayersNoisePath = "/Game/Terrain/Noise";
constexpr AssetId EditLayersNoiseId{Guid{0x656c6e6f69736531ull, 1}};

// 명령과 목록을 줄여 부르는 장면이다. layer는 GUID로 가리킨다.
struct EditLayersScene : LayersScene {
    using LayersScene::LayersScene;

    TerrainEditLayerEditing& Edit() noexcept {
        return Mode()->EditLayers();
    }

    // 줄을 읽을 대상이다. 고른 layer는 편집 모드의 대상이 갖는다(Selected).
    TerrainToolTarget& Target() noexcept {
        return *tools.target;
    }

    Guid Selected() noexcept {
        return Mode()->EditLayer();
    }

    void Select(const Guid& layer) noexcept {
        Mode()->SetEditLayer(layer);
        CHECK(Selected() == layer);
    }

    // 마지막 명령을 undo하면 undone이, redo하면 done이 참인지다. 끝은 redo한 상태다.
    template <class Undone, class Done>
    bool Repeats(Undone&& undone, Done&& done) noexcept {
        const bool isUndone = Level().Undo() && undone();
        return Level().Redo() && done() && isUndone;
    }

    Guid AddStandard() noexcept {
        return Edit().Create(ObjectTypeIdOf<TerrainStandardLayer>());
    }

    Guid AddSplines() noexcept {
        return Edit().Create(ObjectTypeIdOf<TerrainSplineLayer>());
    }

    // layer의 줄을 read로 읽는다. 없으면 실패로 적는다.
    template <class Read>
    void WithEntry(const Guid& layer, Read&& read) noexcept {
        TerrainEditLayerList list(Target());
        CHECK(list.Refresh(Mode()->LayerTargetType()));
        const TerrainEditLayerEntry* entry = list.Find(layer);
        CHECK(entry != nullptr);
        if (entry != nullptr) {
            read(*entry);
        }
    }

    bool IsNamed(const Guid& layer, StringView name) noexcept {
        bool isNamed = false;
        WithEntry(layer, [&](const TerrainEditLayerEntry& entry) noexcept {
            isNamed = entry.nameText.View() == name;
        });
        return isNamed;
    }

    bool IsVisible(const Guid& layer) noexcept {
        bool isVisible = false;
        WithEntry(layer, [&](const TerrainEditLayerEntry& entry) noexcept {
            isVisible = entry.isVisible;
        });
        return isVisible;
    }

    bool IsLocked(const Guid& layer) noexcept {
        bool isLocked = false;
        WithEntry(layer,
                  [&](const TerrainEditLayerEntry& entry) noexcept { isLocked = entry.isLocked; });
        return isLocked;
    }

    // 지금 대상의 알파다. 없으면 NaN이다.
    float Alpha(const Guid& layer) noexcept {
        float alpha = platform::PlatformMath::QuietNaN<float>();
        WithEntry(layer, [&](const TerrainEditLayerEntry& entry) noexcept {
            alpha = entry.alpha ? *entry.alpha : alpha;
        });
        return alpha;
    }

    // 목록이 위부터 expected인지다.
    template <usize Count>
    bool HasOrder(const Guid (&expected)[Count]) noexcept {
        TerrainEditLayerList list(Target());
        CHECK(list.Refresh(Mode()->LayerTargetType()));
        if (list.Entries().Size() != Count) {
            return false;
        }

        usize index = 0;
        for (const Guid& layer : expected) {
            if (list.Entries()[index++].layer != layer) {
                return false;
            }
        }

        return true;
    }

    // 할 수 있고 툴팁이 text인지다.
    bool Allows(Action action, const Guid& layer, StringView text) noexcept {
        const TerrainEditLayerCheck check = Edit().Check(action, layer);
        // 이유가 없는 조작의 도움말은 무효 Text다.
        return check.isAllowed &&
               (text.IsEmpty() ? !check.toolTip.IsValid() : PanelShowsAs(check.toolTip, text));
    }

    // 할 수 없고 툴팁이 text인지다.
    bool Refuses(Action action, const Guid& layer, StringView text) noexcept {
        const TerrainEditLayerCheck check = Edit().Check(action, layer);
        return !check.isAllowed && PanelShowsAs(check.toolTip, text);
    }

    // 마지막 명령을 하지 못한 까닭이 text인지다.
    bool Says(StringView text, ui::NoticeKind kind = ui::NoticeKind::Warning) noexcept {
        const Optional<TerrainEditNotice>& notice = Edit().Notice();
        return notice && notice->kind == kind && PanelShowsAs(notice->message, text);
    }

    // layer에 저장된 시험 정점의 높이다.
    int32 LayerHeight(const Guid& layer) noexcept {
        TerrainHeightImage image;
        CHECK(ReadTerrainLayerHeights(tools.setup.GetWorld(), tools.guid, layer, image));
        const usize at =
            static_cast<usize>(SculptTestVertex.y) * image.size.width + SculptTestVertex.x;
        CHECK(at < image.values.Size());
        return at < image.values.Size() ? image.values[at] : 0;
    }

    // 첫 칸 가운데를 한 번 누른다.
    void Click() noexcept {
        CHECK(Press(At(IntVec2(0, 0))));
        Release(At(IntVec2(0, 0)));
    }

    // Sculpt 도구와 작은 붓으로 바꾼다.
    bool UseSculpt() noexcept {
        return Mode()->SetToolMode(TerrainToolMode::Sculpt) &&
               Set([](TerrainSculptValues& values) noexcept {
                   values.brushRadius = SculptTestRadius;
               }) &&
               Settle();
    }

    // Paint 도구와 작은 붓으로 바꾸고 칠할 layer를 정한다. 한 번에 끝까지 칠한다.
    bool UsePaint(StringView layer) noexcept {
        if (!Mode()->SetToolMode(TerrainToolMode::Paint) ||
            !SetPaint([](TerrainPaintValues& values) noexcept {
                values.brushRadius = SculptTestRadius;
                values.strength = 1.0f;
            })) {
            return false;
        }

        Mode()->SetPaintLayer(Layer(layer));
        return Settle();
    }

    usize Undos() noexcept {
        return Level().UndoCount();
    }

    // 모든 조작을 reason의 까닭으로 할 수 없다.
    void ChecksRefuse(const Guid& layer, const Text& reason) noexcept {
        for (const Action action :
             {Action::Create, Action::Delete, Action::Rename, Action::Show, Action::Alpha,
              Action::Collapse, Action::CollapseAll, Action::Clear, Action::Reorder}) {
            const TerrainEditLayerCheck check = Edit().Check(action, layer);
            CHECK(!check.isAllowed && check.toolTip.IsIdentical(reason));
        }
    }

    // 모든 명령이 reason을 남기고 아무 일도 하지 않는다.
    void CommandsRefuse(const Guid& layer, const Text& reason) noexcept {
        TerrainEditLayerEditing& edit = Edit();
        const auto fails = [&](bool changed) noexcept {
            CHECK(!changed && edit.Notice() && edit.Notice()->message.IsIdentical(reason));
        };
        fails(AddStandard() != Guid{});
        fails(edit.Delete(layer));
        fails(edit.MoveTo(layer, layer));
        fails(edit.Rename(layer, "Fresh"));
        fails(edit.SetVisible(layer, false));
        fails(edit.SetLocked(layer, true));
        fails(edit.SetAlpha(layer, EditLayersHalf));
        fails(edit.ShowOnly(layer));
        fails(edit.ShowAll());
        fails(edit.Clear(layer));
        fails(edit.Collapse(layer));
        fails(edit.CollapseAll());
        fails(edit.BeginAlpha(layer));
    }
};

} // namespace

TEST(TerrainEditLayers_CreateSelectsNew) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const usize undo = scene.Undos();
    CHECK(scene.HasOrder({bottom}) && scene.IsNamed(bottom, "Layer"));
    CHECK(scene.Allows(Action::Create, {}, "Creates a new edit layer"));

    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{});
    CHECK(scene.HasOrder({upper, bottom}));
    CHECK(scene.IsNamed(upper, "Layer1"));
    CHECK(scene.Selected() == upper);
    CHECK(scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Create Layer"));

    const Guid splines = scene.AddSplines();
    REQUIRE(splines != Guid{});
    CHECK(scene.IsNamed(splines, "Splines"));
    scene.WithEntry(splines, [](const TerrainEditLayerEntry& entry) noexcept {
        CHECK(entry.kind == ObjectTypeIdOf<TerrainSplineLayer>());
        CHECK(PanelShowsAs(entry.kindName, "Splines"));
        CHECK(entry.storesData && entry.isVisible && !entry.isLocked);
    });
    scene.WithEntry(upper, [](const TerrainEditLayerEntry& entry) noexcept {
        CHECK(PanelShowsAs(entry.kindName, "Standard"));
        CHECK(entry.storesData);
    });

    // spline layer는 하나만 둔다. 고른 layer는 그대로다.
    CHECK(scene.AddSplines() == Guid{});
    CHECK(
        scene.Says("Cannot create layer of type Splines : 1 layer of this type already exists and "
                   "only 1 is allowed"));
    CHECK(scene.Selected() == splines && scene.Undos() == undo + 2);

    // 고른 layer가 없어지면 맨 아래고, 돌아오면 다시 그 layer다.
    REQUIRE(scene.Level().Undo() && scene.Level().Undo());
    CHECK(scene.HasOrder({bottom}) && scene.Selected() == bottom);
    REQUIRE(scene.Level().Redo() && scene.Level().Redo());
    CHECK(scene.HasOrder({splines, upper, bottom}) && scene.Selected() == splines);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_CreateStopsAtLimit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const int32 limit = TerrainSettings(env.allocator).maxNumberOfLayers;
    for (int32 count = 1; count < limit; ++count) {
        CHECK(scene.Edit().Check(Action::Create, {}).isAllowed);
        REQUIRE(scene.AddStandard() != Guid{});
    }

    constexpr StringView Reached =
        "Currently disabled as the max number of layers has been reached. This can be adjusted in "
        "the terrain settings : maxNumberOfLayers";
    const usize undo = scene.Undos();
    const Guid selected = scene.Selected();
    CHECK(scene.Refuses(Action::Create, {}, Reached));
    CHECK(scene.AddStandard() == Guid{} && scene.Says(Reached));
    CHECK(scene.Undos() == undo && scene.Selected() == selected);
    // 다음 명령이 까닭을 지운다.
    CHECK(scene.Edit().SetLocked(selected, true) && !scene.Edit().Notice());
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_DeleteSelectsBelow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    CHECK(scene.Refuses(Action::Delete, bottom, "The last layer cannot be deleted"));
    CHECK(!scene.Edit().Delete(bottom) && scene.Says("The last layer cannot be deleted"));
    const Guid middle = scene.AddStandard();
    const Guid top = scene.AddStandard();
    REQUIRE(middle != Guid{} && top != Guid{});
    const usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Delete, middle, "Delete the edit layer"));

    // 고르지 않은 layer를 지우면 고른 layer는 그대로다.
    REQUIRE(scene.Edit().Delete(middle));
    CHECK(scene.HasOrder({top, bottom}) && scene.Selected() == top);
    CHECK(scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Delete Layer"));
    CHECK(scene.Repeats(
        [&]() noexcept { return scene.HasOrder({top, middle, bottom}) && scene.Selected() == top; },
        [&]() noexcept { return scene.HasOrder({top, bottom}) && scene.Selected() == top; }));
    REQUIRE(scene.Level().Undo());
    CHECK(scene.HasOrder({top, middle, bottom}));

    // 고른 것이면 바로 아래, 맨 아래였으면 새 맨 아래다.
    scene.Select(middle);
    REQUIRE(scene.Edit().Delete(middle));
    CHECK(scene.Selected() == bottom);
    REQUIRE(scene.Level().Undo());
    scene.Select(bottom);
    REQUIRE(scene.Edit().Delete(bottom));
    CHECK(scene.HasOrder({top, middle}) && scene.Selected() == middle);

    REQUIRE(scene.Edit().SetLocked(top, true));
    CHECK(scene.Refuses(Action::Delete, top, "Cannot delete a locked edit layer"));
    CHECK(!scene.Edit().Delete(top) && scene.Says("Cannot delete a locked edit layer"));
    CHECK(scene.HasNoLogs());

    // 없는 layer는 까닭이 아니라 실패다.
    CHECK(!scene.Edit().Delete(bottom));
    CHECK(scene.Edit().Notice() && scene.Edit().Notice()->kind == ui::NoticeKind::Error);
    CHECK(scene.tools.setup.EditorErrors() == 1);
}

TEST(TerrainEditLayers_MoveTakesPlace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid middle = scene.AddStandard();
    const Guid top = scene.AddStandard();
    REQUIRE(middle != Guid{} && top != Guid{});
    const usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Reorder, bottom, ""));

    // 위로 옮기면 target의 위, 아래로 옮기면 target의 아래다.
    REQUIRE(scene.Edit().MoveTo(bottom, top));
    CHECK(scene.HasOrder({bottom, top, middle}) && scene.Selected() == bottom);
    CHECK(scene.Level().NextUndoTitle() == StringView("Reorder Layer"));
    CHECK(scene.Repeats(
        [&]() noexcept {
            return scene.HasOrder({top, middle, bottom}) && scene.Selected() == bottom;
        },
        [&]() noexcept { return scene.HasOrder({bottom, top, middle}); }));
    REQUIRE(scene.Edit().MoveTo(bottom, middle));
    CHECK(scene.HasOrder({top, middle, bottom}));
    REQUIRE(scene.Edit().MoveTo(top, middle));
    CHECK(scene.HasOrder({middle, top, bottom}) && scene.Selected() == top);
    CHECK(scene.Undos() == undo + 3);

    // 제자리는 아무 일도 아니다.
    CHECK(!scene.Edit().MoveTo(top, top) && !scene.Edit().Notice());
    CHECK(scene.Undos() == undo + 3);
    REQUIRE(scene.Edit().SetLocked(top, true));
    CHECK(scene.Refuses(Action::Reorder, top, "Cannot reorder a locked edit layer"));
    CHECK(!scene.Edit().MoveTo(top, bottom) && scene.Says("Cannot reorder a locked edit layer"));
    // 잠긴 layer의 자리로 갈 수는 있다.
    CHECK(scene.Edit().MoveTo(bottom, top) && scene.HasOrder({middle, bottom, top}));
    CHECK(scene.HasNoLogs());

    CHECK(!scene.Edit().MoveTo(middle, Guid{}) && scene.tools.setup.EditorErrors() == 1);
}

TEST(TerrainEditLayers_RenameFollowsRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{});
    TerrainEditLayerEditing& edit = scene.Edit();
    const usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Rename, bottom, "Rename the edit layer"));

    // 빈칸과 점이 있어도 된다. 앞뒤 빈칸은 뺀다. 이름을 바꾼 layer를 고른다.
    REQUIRE(edit.Rename(bottom, "  Base v2.1  "));
    CHECK(scene.IsNamed(bottom, "Base v2.1") && scene.Selected() == bottom);
    CHECK(scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Rename Edit Layer"));

    // 지금 이름 그대로면 아무 일도 없고, 대소문자만 달라도 바뀐다.
    CHECK(!edit.Rename(bottom, "Base v2.1") && !edit.Notice());
    CHECK(scene.Undos() == undo + 1);
    REQUIRE(edit.Rename(bottom, "BASE v2.1"));
    CHECK(scene.IsNamed(bottom, "BASE v2.1") && scene.Undos() == undo + 2);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.IsNamed(bottom, "Base v2.1"));
    REQUIRE(scene.Level().Redo());
    CHECK(scene.IsNamed(bottom, "BASE v2.1"));

    constexpr StringView Exists = "This edit layer name already exists";
    constexpr StringView Empty = "Edit layer name cannot be empty";
    constexpr StringView Invalid = "This edit layer name cannot be used";
    CHECK(edit.NameProblem("Fresh", bottom).IsEmpty());
    CHECK(edit.NameProblem("base V2.1", bottom).IsEmpty());
    CHECK(PanelShowsAs(edit.NameProblem("base V2.1", upper), Exists));
    CHECK(PanelShowsAs(edit.NameProblem(" \t", upper), Empty));
    CHECK(PanelShowsAs(edit.NameProblem("none", upper), Invalid));
    CHECK(PanelShowsAs(edit.NameProblem(StringView("\xff", 1), upper), Invalid));
    CHECK(!edit.Rename(upper, "base V2.1") && scene.Says(Exists));
    CHECK(!edit.Rename(upper, "") && scene.Says(Empty));
    CHECK(!edit.Rename(upper, "None") && scene.Says(Invalid));
    CHECK(scene.IsNamed(upper, "Layer1") && scene.Undos() == undo + 2);

    REQUIRE(edit.SetLocked(upper, true));
    CHECK(scene.Refuses(Action::Rename, upper, "Cannot rename a locked edit layer"));
    CHECK(!edit.Rename(upper, "Fresh") && scene.Says("Cannot rename a locked edit layer"));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_ShowAndLock) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid middle = scene.AddStandard();
    const Guid top = scene.AddStandard();
    REQUIRE(middle != Guid{} && top != Guid{});
    TerrainEditLayerEditing& edit = scene.Edit();
    usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Show, bottom, "Toggle the visibility of the edit layer"));

    // 숨기면 고른 layer가 그대로고, 보이게 하면 그 layer다.
    REQUIRE(edit.SetVisible(bottom, false));
    CHECK(!scene.IsVisible(bottom) && scene.Selected() == top);
    CHECK(scene.Level().NextUndoTitle() == StringView("Set Layer Visibility"));
    CHECK(scene.Repeats([&]() noexcept { return scene.IsVisible(bottom); },
                        [&]() noexcept { return !scene.IsVisible(bottom); }));
    CHECK(!edit.SetVisible(bottom, false));
    REQUIRE(edit.SetVisible(bottom, true));
    CHECK(scene.IsVisible(bottom) && scene.Selected() == bottom);
    CHECK(scene.Undos() == undo + 2);

    REQUIRE(edit.SetLocked(bottom, true));
    CHECK(scene.IsLocked(bottom) && scene.Undos() == undo + 3);
    CHECK(scene.Level().NextUndoTitle() == StringView("Set Layer Locked"));
    CHECK(scene.Repeats([&]() noexcept { return !scene.IsLocked(bottom); },
                        [&]() noexcept { return scene.IsLocked(bottom); }));
    CHECK(!edit.SetLocked(bottom, true) && scene.Undos() == undo + 3);
    constexpr StringView Locked = "Cannot change the visibility of a locked edit layer";
    CHECK(scene.Refuses(Action::Show, bottom, Locked));
    CHECK(!edit.SetVisible(bottom, false) && scene.Says(Locked));
    REQUIRE(edit.SetLocked(bottom, false));
    CHECK(!scene.IsLocked(bottom));

    undo = scene.Undos();
    REQUIRE(edit.ShowOnly(middle));
    CHECK(!scene.IsVisible(bottom) && scene.IsVisible(middle) && !scene.IsVisible(top));
    CHECK(scene.Selected() == middle);
    CHECK(scene.Level().NextUndoTitle() == StringView("Show Only Selected Layer"));
    const auto showsAll = [&]() noexcept {
        return scene.IsVisible(bottom) && scene.IsVisible(middle) && scene.IsVisible(top);
    };
    const auto showsMiddle = [&]() noexcept {
        return !scene.IsVisible(bottom) && scene.IsVisible(middle) && !scene.IsVisible(top);
    };
    CHECK(scene.Repeats(showsAll, showsMiddle));
    // 바뀌는 것이 없어도 고른다. 숨긴 layer가 고른 채 남지 않는다.
    scene.Select(top);
    CHECK(!edit.ShowOnly(middle) && !edit.Notice() && scene.Selected() == middle);
    CHECK(scene.Undos() == undo + 1);
    REQUIRE(edit.ShowAll());
    CHECK(scene.IsVisible(bottom) && scene.IsVisible(middle) && scene.IsVisible(top));
    CHECK(scene.Selected() == middle && !edit.ShowAll());
    CHECK(scene.Level().NextUndoTitle() == StringView("Show All Layers"));
    CHECK(scene.Undos() == undo + 2);
    CHECK(scene.Repeats(showsMiddle, showsAll));
    CHECK(scene.HasNoLogs());
}

// 알파는 지금 도구가 고치는 대상의 것이다.
TEST(TerrainEditLayers_AlphaFollowsTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid layer = scene.Selected();
    TerrainEditLayerEditing& edit = scene.Edit();
    const usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Alpha, layer, "Set the edit layer's alpha"));
    REQUIRE(edit.SetAlpha(layer, EditLayersHalf));
    CHECK(scene.Alpha(layer) == EditLayersHalf && scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Set Layer Alpha"));
    CHECK(!edit.SetAlpha(layer, EditLayersHalf) && scene.Undos() == undo + 1);
    // 칠의 알파는 0보다 작지 않다.
    REQUIRE(edit.SetAlpha(layer, -1.0f));
    CHECK(scene.Alpha(layer) == 0.0f);

    REQUIRE(scene.UseSculpt());
    CHECK(scene.Alpha(layer) == 1.0f);
    REQUIRE(edit.SetAlpha(layer, -2.0f));
    CHECK(scene.Alpha(layer) == -1.0f);
    CHECK(!edit.SetAlpha(layer, platform::PlatformMath::QuietNaN<float>()) && !edit.Notice());
    CHECK(scene.Alpha(layer) == -1.0f && scene.Undos() == undo + 3);

    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility));
    CHECK(!math::IsFinite(scene.Alpha(layer)));
    CHECK(!edit.Check(Action::Alpha, layer).isAllowed && !edit.BeginAlpha(layer));

    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Sculpt));
    const Guid splines = scene.AddSplines();
    REQUIRE(splines != Guid{});
    constexpr StringView Unsupported =
        "Cannot change alpha : the type of layer Splines (Splines) doesn't support alpha";
    CHECK(scene.Refuses(Action::Alpha, splines, Unsupported));
    CHECK(!edit.SetAlpha(splines, EditLayersHalf) && scene.Says(Unsupported));
    REQUIRE(edit.SetLocked(layer, true));
    constexpr StringView Locked = "Cannot change the alpha of a locked edit layer";
    CHECK(scene.Refuses(Action::Alpha, layer, Locked));
    CHECK(!edit.BeginAlpha(layer) && scene.Says(Locked) && !edit.IsDraggingAlpha());
    // 시작하지 못한 끌기의 값은 버린다.
    edit.DragAlpha(EditLayersHalf);
    CHECK(!edit.EndAlpha() && scene.Alpha(layer) == -1.0f);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_AlphaDragIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env) && scene.UseSculpt());
    const Guid layer = scene.Selected();
    TerrainEditLayerEditing& edit = scene.Edit();
    scene.Click();
    REQUIRE(scene.Settle());
    const usize undo = scene.Undos();
    const int32 before = scene.Height();
    REQUIRE(edit.BeginAlpha(layer));
    CHECK(edit.IsDraggingAlpha() && scene.Level().IsOpen());
    edit.DragAlpha(EditLayersHalf);
    edit.DragAlpha(platform::PlatformMath::QuietNaN<float>());
    CHECK(scene.Alpha(layer) == EditLayersHalf);
    // 범위 밖은 끝 값이다.
    edit.DragAlpha(2.0f);
    CHECK(scene.Alpha(layer) == 1.0f);
    edit.DragAlpha(EditLayersQuarter);
    CHECK(edit.EndAlpha());
    CHECK(!edit.IsDraggingAlpha() && !scene.Level().IsOpen());
    CHECK(scene.Alpha(layer) == EditLayersQuarter && scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Set Layer Alpha"));
    REQUIRE(scene.Settle());
    const int32 after = scene.Height();
    CHECK(after != before);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Alpha(layer) == 1.0f && scene.Height() == before);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(scene.Alpha(layer) == EditLayersQuarter && scene.Height() == after);

    // 시작한 값으로 놓으면 undo가 남지 않는다.
    REQUIRE(edit.BeginAlpha(layer));
    edit.DragAlpha(EditLayersHalf);
    edit.DragAlpha(EditLayersQuarter);
    CHECK(!edit.EndAlpha() && scene.Undos() == undo + 1);
    CHECK(!edit.EndAlpha());

    // Esc가 되돌린다.
    REQUIRE(edit.BeginAlpha(layer));
    edit.DragAlpha(EditLayersHalf);
    {
        EditorModeCall call(scene.modes);
        CHECK(call.Mode()->OnKey(*scene.view, {.key = input::Key::Escape, .down = true}));
    }

    CHECK(!edit.IsDraggingAlpha() && !scene.Level().IsOpen());
    CHECK(scene.Alpha(layer) == EditLayersQuarter && scene.Undos() == undo + 1);
    // 그 뒤의 누름은 여느 때와 같다.
    scene.Click();
    CHECK(scene.Undos() == undo + 2);
    CHECK(scene.HasNoLogs());
}

// 끄는 중에 다른 일을 하면 먼저 확정한다.
TEST(TerrainEditLayers_AlphaDragEndsFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env) && scene.UseSculpt());
    const Guid layer = scene.Selected();
    TerrainEditLayerEditing& edit = scene.Edit();
    const usize undo = scene.Undos();
    const auto drag = [&](float alpha) noexcept {
        CHECK(edit.BeginAlpha(layer));
        edit.DragAlpha(alpha);
        CHECK(scene.Level().IsOpen());
    };

    drag(0.9f);
    CHECK(edit.SetLocked(layer, true) && scene.Undos() == undo + 2);
    CHECK(edit.SetLocked(layer, false) && scene.Undos() == undo + 3);
    CHECK(scene.Alpha(layer) == 0.9f);

    drag(0.8f);
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Smooth));
    CHECK(!edit.IsDraggingAlpha() && !scene.Level().IsOpen());
    CHECK(scene.Alpha(layer) == 0.8f && scene.Undos() == undo + 4);

    // 다른 끌기도 앞의 것을 확정한다.
    drag(0.7f);
    drag(0.6f);
    CHECK(edit.EndAlpha() && scene.Undos() == undo + 6);

    // viewport의 누름도 확정한 뒤 시작한다.
    drag(0.65f);
    scene.Click();
    CHECK(!edit.IsDraggingAlpha() && scene.Alpha(layer) == 0.65f);
    CHECK(scene.Undos() == undo + 8);

    const Guid first = scene.Mode()->TerrainGuid();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(second != Guid{} && scene.Settle() && scene.Mode()->SetTerrain(first));
    drag(0.55f);
    REQUIRE(scene.Mode()->SetTerrain(second));
    CHECK(!edit.IsDraggingAlpha() && !scene.Level().IsOpen());
    CHECK(scene.Alpha(layer) == 0.55f && scene.Undos() == undo + 9);
    REQUIRE(scene.Mode()->SetTerrain(first));

    drag(EditLayersHalf);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Level().IsOpen() && scene.Undos() == undo + 10);
    CHECK(scene.HasNoLogs());
}

// 레벨 쪽이 끌기를 취소하면(레벨 닫기, Tryout) 놓고, 나머지 값은 버린다.
TEST(TerrainEditLayers_AlphaDragEndedByLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env) && scene.UseSculpt());
    const Guid layer = scene.Selected();
    TerrainEditLayerEditing& edit = scene.Edit();
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    const usize undo = scene.Undos();
    REQUIRE(edit.BeginAlpha(layer));
    edit.DragAlpha(EditLayersHalf);
    const auto canceled = levels.Commands().CancelDocumentDrags(levels.Document()->Id());
    REQUIRE(canceled && canceled.Value() == 1);
    CHECK(!edit.IsDraggingAlpha() && !scene.Level().IsOpen());
    CHECK(scene.Alpha(layer) == 1.0f && scene.Undos() == undo);
    edit.DragAlpha(EditLayersQuarter);
    CHECK(!edit.EndAlpha() && !edit.Notice() && scene.Alpha(layer) == 1.0f);

    REQUIRE(edit.BeginAlpha(layer));
    edit.DragAlpha(EditLayersQuarter);
    CHECK(edit.EndAlpha() && scene.Undos() == undo + 1);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_ClearFollowsTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    scene.tools.withHoleLayer = true;
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{} && scene.UsePaint("Grass"));
    scene.Click();
    REQUIRE(scene.UseSculpt());
    const int32 flat = scene.LayerHeight(upper);
    scene.Click();
    REQUIRE(scene.LayerHeight(upper) > flat && scene.Weight(OpsGrass) > 0);
    TerrainEditLayerEditing& edit = scene.Edit();
    const usize undo = scene.Undos();
    CHECK(scene.Allows(Action::Clear, upper,
                       "Clears all sculpting heightmap data for this edit layer."));
    scene.Select(bottom);
    REQUIRE(edit.Clear(upper));
    CHECK(scene.LayerHeight(upper) == flat);
    CHECK(scene.Selected() == upper && scene.Weight(OpsGrass) > 0);
    CHECK(scene.Level().NextUndoTitle() == StringView("Clear Edit Layer Heightmap Data"));
    CHECK(scene.Repeats([&]() noexcept { return scene.LayerHeight(upper) > flat; },
                        [&]() noexcept { return scene.LayerHeight(upper) == flat; }));

    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Paint));
    CHECK(scene.Allows(Action::Clear, upper,
                       "Clears all target layer weightmap data for this edit layer."));
    REQUIRE(edit.Clear(upper));
    CHECK(scene.Weight(OpsGrass) == 0 && scene.Undos() == undo + 2);
    CHECK(scene.Level().NextUndoTitle() == StringView("Clear Edit Layer Weightmap Data"));
    // 지울 것이 없으면 고르기만 한다.
    scene.Select(bottom);
    CHECK(!edit.Clear(upper) && !edit.Notice() && scene.Undos() == undo + 2);
    CHECK(scene.Selected() == upper);
    CHECK(scene.Repeats([&]() noexcept { return scene.Weight(OpsGrass) > 0; },
                        [&]() noexcept { return scene.Weight(OpsGrass) == 0; }));
    REQUIRE(scene.Level().Undo());

    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt) &&
            scene.Mode()->SetTool(TerrainToolKind::Visibility));
    CHECK(scene.Allows(Action::Clear, upper,
                       "Removes all holes painted in visibility for this edit layer."));
    {
        const auto unrecorded = scene.Level().BeginUnrecorded();
        const TerrainVertexRect vertex{SculptTestVertex, SculptTestVertex};
        TerrainDiscardChangeSink discard;
        auto opened =
            TerrainWorldEdit::Open(scene.tools.setup.GetWorld(), scene.tools.guid, vertex, discard);
        const uint8 hole = 255;
        REQUIRE(opened && opened.Value().Data().WriteWeights(upper, EngineTerrainHoleLayerId,
                                                             vertex, Span<const uint8>(&hole, 1)));
    }

    // 구멍만 지운다.
    REQUIRE(scene.Settle() && edit.Clear(upper));
    CHECK(scene.Level().NextUndoTitle() == StringView("Clear Edit Layer Visibility Data"));
    CHECK(scene.Repeats([&]() noexcept { return scene.Weight(EngineTerrainHoleLayerId) == 255; },
                        [&]() noexcept {
                            return scene.Weight(EngineTerrainHoleLayerId) == 0 &&
                                   scene.Weight(OpsGrass) > 0;
                        }));

    // 까닭은 그 layer에 도구를 쓸 수 없는 까닭과 같다.
    REQUIRE(edit.SetVisible(upper, false));
    const TerrainEditLayerCheck hidden = edit.Check(Action::Clear, upper);
    CHECK(!hidden.isAllowed &&
          hidden.toolTip.IsIdentical(TerrainEditBlockText(TerrainEditBlock::LayerHidden)));
    REQUIRE(edit.SetLocked(bottom, true));
    CHECK(!edit.Clear(bottom) && edit.Notice() &&
          edit.Notice()->message.IsIdentical(TerrainEditBlockText(TerrainEditBlock::LayerLocked)));
    const Guid splines = scene.AddSplines();
    REQUIRE(splines != Guid{});
    CHECK(edit.Check(Action::Clear, splines)
              .toolTip.IsIdentical(TerrainEditBlockText(TerrainEditBlock::LayerSplines)));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayers_CollapseOntoBelow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    TerrainEditLayerEditing& edit = scene.Edit();
    constexpr StringView NotEnough = "Not enough layers to do collapse";
    CHECK(scene.Refuses(Action::Collapse, bottom, NotEnough));
    CHECK(scene.Refuses(Action::CollapseAll, {}, NotEnough));
    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{} && scene.UseSculpt());
    scene.Click();
    const int32 merged = scene.Height();
    usize undo = scene.Undos();
    CHECK(scene.Refuses(Action::Collapse, bottom, "Cannot collapse the first layer"));
    CHECK(scene.Allows(Action::Collapse, upper, "Collapse layer 'Layer1' onto layer 'Layer'"));
    REQUIRE(edit.Collapse(upper));
    CHECK(scene.HasOrder({bottom}) && scene.Selected() == bottom);
    CHECK(scene.Undos() == undo + 1 && scene.Height() == merged);
    CHECK(scene.LayerHeight(bottom) == merged);
    CHECK(scene.Level().NextUndoTitle() == StringView("Collapse Layer"));
    CHECK(scene.Repeats(
        [&]() noexcept { return scene.HasOrder({upper, bottom}) && scene.Selected() == bottom; },
        [&]() noexcept {
            return scene.HasOrder({bottom}) && scene.LayerHeight(bottom) == merged;
        }));
    REQUIRE(scene.Level().Undo());

    // 잠긴 layer와 spline layer다.
    REQUIRE(edit.SetLocked(upper, true));
    constexpr StringView TopLocked =
        "Cannot collapse layer 'Layer1' onto layer 'Layer'. Layer 'Layer1' will be deleted in the "
        "operation but it is currently locked";
    CHECK(scene.Refuses(Action::Collapse, upper, TopLocked));
    CHECK(!edit.Collapse(upper) && scene.Says(TopLocked));
    CHECK(scene.Refuses(Action::CollapseAll, {},
                        "Cannot collapse all layers. 'Layer1' is included in the collapse but is "
                        "locked."));
    REQUIRE(edit.SetLocked(bottom, true));
    CHECK(scene.Refuses(Action::CollapseAll, {},
                        "Cannot collapse all layers. 'Layer, Layer1' are included in the collapse "
                        "but are locked."));
    REQUIRE(edit.SetLocked(upper, false));
    CHECK(scene.Refuses(Action::Collapse, upper,
                        "Cannot collapse layer 'Layer1' onto layer 'Layer'. Destination layer "
                        "'Layer' is currently locked"));
    REQUIRE(edit.SetLocked(bottom, false));

    const Guid splines = scene.AddSplines();
    const Guid top = scene.AddStandard();
    REQUIRE(splines != Guid{} && top != Guid{});
    CHECK(scene.Refuses(Action::Collapse, top,
                        "Cannot collapse layer 'Layer2' onto layer 'Splines'. The type of layer "
                        "'Splines' (Splines) doesn't support being collapsed away"));

    // 모두 합치면 숨긴 layer의 자료는 버린다.
    REQUIRE(edit.SetVisible(upper, false) && scene.Settle());
    const int32 shown = scene.Height();
    CHECK(shown != merged);
    undo = scene.Undos();
    CHECK(
        scene.Allows(Action::CollapseAll, {},
                     "Collapse all layers into 'Layer', preserving data while removing all script "
                     "brushes and hidden edit layer data."));
    REQUIRE(edit.CollapseAll());
    CHECK(scene.HasOrder({bottom}) && scene.Selected() == bottom);
    CHECK(scene.Height() == shown && scene.Undos() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Collapse All Layers"));
    CHECK(scene.Repeats(
        [&]() noexcept { return scene.HasOrder({top, splines, upper, bottom}); },
        [&]() noexcept { return scene.HasOrder({bottom}) && scene.Selected() == bottom; }));
    REQUIRE(scene.Level().Undo());

    // spline layer가 맨 아래면 위의 것을 받지 않는다.
    REQUIRE(edit.MoveTo(splines, bottom));
    CHECK(scene.Refuses(Action::CollapseAll, {},
                        "Cannot collapse all layers onto layer 'Splines'. The type of layer "
                        "'Splines' doesn't support being collapsed away"));
    CHECK(!edit.CollapseAll() && scene.HasOrder({top, upper, bottom, splines}));
    CHECK(scene.HasNoLogs());
}

// 합치기 전에 남은 spline 갱신을 마친다. 못 마치면 합치지 않는다: 합친 뒤에는 고칠 길이 없다.
TEST(TerrainEditLayers_CollapseFinishesSplines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid splines = scene.AddSplines();
    REQUIRE(splines != Guid{} && scene.Settle());
    ServiceTerrainScene& setup = scene.tools.setup;
    const auto isRequested = [&]() noexcept {
        return setup.Subsystem().SplineRequest(scene.tools.guid) != 0;
    };
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        const double row = static_cast<double>(SculptTestVertex.y);
        REQUIRE(terrain_spline::AddUpdateSpline(
                    setup.GetWorld(), scene.Info().Owner(), Vec3d(1.0, row, EditLayersSplineHeight),
                    Vec3d(12.0, row, EditLayersSplineHeight), scene.Layer("Grass"))
                    .IsReady());
    }

    const auto isRaised = [&]() noexcept {
        return terrain_spline::IsSplineHeight(static_cast<uint16>(scene.LayerHeight(bottom)),
                                              EditLayersSplineHeight);
    };
    TerrainEditLayerEditing& edit = scene.Edit();
    CHECK(isRequested() && !isRaised());
    REQUIRE(edit.Collapse(splines));
    CHECK(!isRequested() && isRaised() && scene.HasOrder({bottom}));
    REQUIRE(scene.Level().Undo());
    CHECK(!isRaised() && scene.HasOrder({splines, bottom}));
    REQUIRE(scene.Settle());

    const auto modulate = [&](const AssetId& texture) noexcept {
        const AssetId grass[] = {OpsGrass};
        const bool isSet =
            setup.SetSplineModulation(OpsGrass, texture, TerrainSplineModulationColorMask::Green);
        setup.services.NotifyPackagesChanged(grass);
        return isSet && isRequested();
    };
    const uint8 texels[] = {0, 0};
    REQUIRE(setup.MakeTexture(EditLayersNoisePath, EditLayersNoiseId, IntVec2(1, 1), texels,
                              TextureSourceFormat::GA8));
    REQUIRE(modulate(EditLayersNoiseId));
    const usize undo = scene.Undos();
    constexpr StringView Failed =
        "The layers were not collapsed because the splines could not be applied to the terrain "
        "first. The Output Log has the details.";
    CHECK(!edit.Collapse(splines) && scene.Says(Failed, ui::NoticeKind::Error));
    CHECK(!edit.CollapseAll() && scene.Says(Failed, ui::NoticeKind::Error));
    CHECK(isRequested() && scene.Undos() == undo && scene.HasOrder({splines, bottom}));
    REQUIRE(modulate({}));
    REQUIRE(edit.CollapseAll());
    CHECK(isRaised() && scene.HasOrder({bottom}));
}

// 편집 모드에 들어가면 spline을 모두 다시 반영한다.
TEST(TerrainEditLayers_ModeRequestsSplines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.Start(env) && scene.AddSplines() != Guid{} && scene.Settle());
    const auto isRequested = [&]() noexcept {
        return scene.tools.setup.Subsystem().SplineRequest(scene.tools.guid) != 0;
    };
    scene.tools.setup.services.Tick();
    REQUIRE(!isRequested());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!isRequested());
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(isRequested());
    scene.tools.setup.services.Tick();
    CHECK(!isRequested() && scene.HasNoLogs());
}

// 도구마다 고치는 대상이다. Manage 탭의 도구와 영역 선택은 앞 도구의 대상 그대로다.
TEST(TerrainEditLayers_ToolsChooseTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.LayerTargetType() == TerrainToolTargetType::Heightmap);
    usize count = 0;
    for (const TerrainToolMode tab :
         {TerrainToolMode::Sculpt, TerrainToolMode::Paint, TerrainToolMode::Manage}) {
        for (const TerrainToolKind kind : TerrainToolsOf(tab)) {
            const TerrainToolTargetType before = mode.LayerTargetType();
            REQUIRE(mode.SetTool(kind));
            const bool isMask = kind == TerrainToolKind::Mask || kind == TerrainToolKind::PaintMask;
            const bool isManage = tab == TerrainToolMode::Manage;
            TerrainToolTargetType expected = before;
            if (!isMask && tab == TerrainToolMode::Paint) {
                expected = TerrainToolTargetType::Weightmap;
            } else if (kind == TerrainToolKind::Visibility) {
                expected = TerrainToolTargetType::Visibility;
            } else if (!isMask && !isManage) {
                expected = TerrainToolTargetType::Heightmap;
            }

            CHECK(mode.LayerTargetType() == expected);
            CHECK(mode.AffectsEditLayers() ==
                  (kind == TerrainToolKind::ImportExport || (!isMask && !isManage)));
            ++count;
        }
    }

    CHECK(count == TerrainToolKindCount);
}

TEST(TerrainEditLayers_ToolsWriteSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{} && scene.UseSculpt());
    CHECK(scene.Mode()->EditLayer() == upper);
    const int32 base = scene.LayerHeight(bottom);
    const int32 flat = scene.LayerHeight(upper);
    scene.Click();
    CHECK(scene.LayerHeight(bottom) == base && scene.LayerHeight(upper) > flat);

    // 차례를 바꿔도 고른 layer 그대로다.
    REQUIRE(scene.Edit().MoveTo(bottom, upper));
    scene.Mode()->SetEditLayer(upper);
    const int32 raised = scene.LayerHeight(upper);
    scene.Click();
    CHECK(scene.LayerHeight(bottom) == base && scene.LayerHeight(upper) > raised);

    scene.Mode()->SetEditLayer(bottom);
    REQUIRE(scene.UsePaint("Rock"));
    scene.Click();
    CHECK(scene.Weight(OpsRock) > 0);
    scene.Mode()->SetEditLayer(upper);
    CHECK(scene.Weight(OpsRock) == 0);

    // 고른 layer가 잠기면 도구가 그 까닭을 알린다.
    REQUIRE(scene.Edit().SetLocked(upper, true));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::LayerLocked);
    scene.Mode()->SetEditLayer(bottom);
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    CHECK(scene.HasNoLogs());
}

// 고른 layer는 지형마다 남는다. 다른 지형에 갔다 오거나 모드를 껐다 켜도 그대로다.
TEST(TerrainEditLayers_RemembersSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid bottom = scene.Selected();
    const Guid upper = scene.AddStandard();
    REQUIRE(upper != Guid{} && scene.Selected() == upper);
    const Guid first = scene.Mode()->TerrainGuid();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(second != Guid{} && scene.Settle());

    REQUIRE(scene.Mode()->SetTerrain(second));
    const Guid other = scene.Selected();
    CHECK(other != Guid{} && other != upper && other != bottom);
    REQUIRE(scene.Mode()->SetTerrain(first));
    CHECK(scene.Selected() == upper);

    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id) && scene.Mode()->SetTerrain(first));
    CHECK(scene.Selected() == upper);
    // 다시 고르면 그것이 남는다.
    scene.Select(bottom);
    REQUIRE(scene.Mode()->SetTerrain(second) && scene.Mode()->SetTerrain(first));
    CHECK(scene.Selected() == bottom);
    CHECK(scene.HasNoLogs());
}

// Tryout 중이거나 다른 편집이 열려 있으면 아무 명령도 하지 않는다.
TEST(TerrainEditLayers_NothingWhileBlocked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const Guid layer = scene.Selected();
    const usize undo = scene.Undos();
    scene.block = EditorModeBlock::Tryout;
    scene.ChecksRefuse(layer, TerrainEditBlockText(TerrainEditBlock::Tryout));
    scene.CommandsRefuse(layer, TerrainEditBlockText(TerrainEditBlock::Tryout));
    scene.block = EditorModeBlock::None;
    {
        editor::TransactionScope open(scene.Level(), "Other");
        REQUIRE(open.IsOpen());
        scene.CommandsRefuse(layer, TerrainEditLayerBusyText());
        CHECK(open.Cancel());
    }

    CHECK(scene.Undos() == undo && scene.Selected() == layer);
    CHECK(scene.HasNoLogs());
}

// 지형이 없거나 주인이 없는 지형이다.
TEST(TerrainEditLayers_NothingWithoutOwner) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayersScene scene(env);
    REQUIRE(scene.Start(env, false));
    scene.ChecksRefuse({}, TerrainEditBlockText(TerrainEditBlock::NoTerrain));
    scene.CommandsRefuse({}, TerrainEditBlockText(TerrainEditBlock::NoTerrain));

    ServiceTerrainScene& setup = scene.tools.setup;
    ObjectHandle region{};
    ObjectHandle component{};
    {
        const auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded && setup.SpawnTerrain(false) && setup.SpawnRegion(region, component));
        REQUIRE(setup.GetWorld().DestroyActor(setup.spawned.owner));
        REQUIRE(setup.GetWorld().Settle());
    }

    REQUIRE(scene.Settle() && scene.Mode()->SetTerrain(OpsTerrainGuid()));
    CHECK(scene.Selected() == Guid{});
    scene.ChecksRefuse(OpsLayerGuid(OpsBase), TerrainEditBlockText(TerrainEditBlock::NoOwner));
    scene.CommandsRefuse(OpsLayerGuid(OpsBase), TerrainEditBlockText(TerrainEditBlock::NoOwner));
    CHECK(scene.Undos() == 0);
    CHECK(scene.HasNoLogs());
}

} // namespace rocks::test::terrain_editor::edit_layer_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
