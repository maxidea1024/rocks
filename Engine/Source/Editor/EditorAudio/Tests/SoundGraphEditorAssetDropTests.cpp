#include "SoundGraphEditorTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphPinValue.h>
#include <UiCore/DragEvent.h>

// Asset Browser의 에셋을 그래프에 놓기 시험이다(Docs/Design/AudioSystem 3.60a.8절): 수식키와 개수에
// 따른 일, 핀 위, Patch와 재귀, 받지 않는 까닭, 읽기 전용, 창을 닫은 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_asset_drop_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using editor::AssetDragItem;
using editor::AssetDragOperation;
using nodegraph::PinDirection;

namespace {

// 노드가 없는 그래프 자리다.
constexpr Vec2 EmptySpot{4000, 4000};
constexpr uint64 MissingPatchId = 3699;
constexpr uint64 LatePatchId = 3608;
constexpr StringView LatePatchPath = "/Game/Sounds/LatePatch";
constexpr StringView ClipPlayer = "Sound.ClipPlayer.Mono";
constexpr StringView BankPlayer = "Sound.WaveTablePlayer";
constexpr StringView ClipArrayGet = "Sound.ArrayGet.Clip";

constexpr ui::KeyChord NoKeys{};
constexpr ui::KeyChord Shift{.shift = true};
constexpr ui::KeyChord Alt{.alt = true};
constexpr ui::KeyChord ShiftAlt{.shift = true, .alt = true};

constexpr StringView ConnectHint =
    "Add a node with {Name} as a connected input (Shift: set on the node, Alt: only the input)";
constexpr StringView ConnectManyHint =
    "Add a node with {Name} as a connected input (Alt: only the input)";
constexpr StringView ValueHint = "Add a node with {Name} set on it";
constexpr StringView InputHint = "Add a graph input with {Name}";

AssetDragItem Item(uint64 id, TypeId type) noexcept {
    return {.path = "/Game/Sounds/Dragged", .asset = FixedId(id), .type = type};
}

AssetDragItem ClipItem(uint64 id = ClickId) noexcept {
    return Item(id, ObjectTypeIdOf<SoundClip>());
}

AssetDragItem BankItem() noexcept {
    return Item(BankId, ObjectTypeIdOf<WaveTableBank>());
}

AssetDragItem PatchItem(uint64 id = PatchId) noexcept {
    return Item(id, ObjectTypeIdOf<SoundGraphPatch>());
}

struct AssetDropScene : WindowScene {
    using WindowScene::WindowScene;

    // clip 둘, bank, 안쪽 Patch를 부르는 Patch를 만든다(모두 닫힌 채다).
    bool MakeAssets() noexcept {
        SoundScene& sounds = preview.sounds;
        return ready && Register() && sounds.MakeGraph() && sounds.MakeBank() &&
               sounds.MakeClip(LongPath, LongId, LongFrames);
    }

    bool OpenGraph(StringView path) noexcept {
        return MakeAssets() && OpenNew(path) && Settle();
    }

    SharedPtr<AssetDragOperation> Drag(Span<const AssetDragItem> items) noexcept {
        auto drag = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator,
                                                           SharedPtr<ui::TextShaper>(shaper));
        return drag && drag.Value()->Initialize(items, Text::FromValue("Dragged"))
                   ? drag.Value()
                   : SharedPtr<AssetDragOperation>();
    }

    ui::DragEvent EventAt(const SharedPtr<AssetDragOperation>& drag, Vec2 graph,
                          ui::KeyChord modifiers = {}) noexcept {
        const Vec2 local = Canvas().View().GraphToPanel(graph);
        ui::PointerEvent pointer{ui::PointerEventType::Move,
                                 Canvas().GetGeometry().render.Apply(local)};
        return {.pointer = pointer, .modifiers = modifiers, .operation = drag};
    }

    // items를 graph 점에 놓는다. 판정이 Accept, 표시 글이 hint이고 처리됐으면 참이다.
    bool Drop(Span<const AssetDragItem> items, Vec2 graph, ui::KeyChord modifiers,
              StringView hint) noexcept {
        const auto drag = Drag(items);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = EventAt(drag, graph, modifiers);
        return Canvas().OnDragOver(event) == ui::DragOverReply::Accept &&
               drag->Verdict() == ui::DragOverReply::Accept &&
               drag->ShownText().SourcePattern() == hint && Canvas().OnDrop(event);
    }

    // items를 graph 점이 hint 글로 받지 않고, 놓아도 문서가 그대로인지다.
    bool Rejects(Span<const AssetDragItem> items, Vec2 graph, StringView hint) noexcept {
        const auto drag = Drag(items);
        if (!drag) {
            return false;
        }

        const usize nodes = NodeCount();
        const usize edges = EdgeCount();
        const ui::DragEvent event = EventAt(drag, graph);
        return Canvas().OnDragOver(event) == ui::DragOverReply::Reject &&
               drag->ShownText().SourcePattern() == hint && !Canvas().OnDrop(event) &&
               Canvas().OpenedActionMenu() == nullptr && NodeCount() == nodes &&
               EdgeCount() == edges;
    }

    // 열린 노드 메뉴에 type 항목이 있는지다.
    bool Offers(StringView type) noexcept {
        const editor::GraphActionMenu* menu = Canvas().OpenedActionMenu();
        const Name name = preview.sounds.Intern(type);
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).nodeType == name) {
                return true;
            }
        }

        return false;
    }

    // 열린 노드 메뉴에서 type을 고른다.
    bool Choose(StringView type) noexcept {
        editor::GraphActionMenu* menu = Canvas().OpenedActionMenu();
        const Name name = preview.sounds.Intern(type);
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).nodeType == name) {
                return menu->ChooseEntry(at) && Settle();
            }
        }

        return false;
    }

    // 노드 메뉴로 displayName 노드를 더하고 화면에 맞춘다. 돌려주는 값은 그 노드다.
    Guid AddNode(StringView displayName) noexcept {
        if (!AddFromMenu(displayName) || !Settle() || Canvas().Selection().Count() != 1) {
            return Guid{};
        }

        const Guid node = *Canvas().Selection().begin();
        return Canvas().FitAll() && Settle() ? node : Guid{};
    }

    // node 핀의 연결점이 있는 그래프 점이다.
    Vec2 PinPoint(Guid node, StringView pin,
                  PinDirection direction = PinDirection::Input) noexcept {
        const Optional<Vec2> end =
            Canvas().PinEndpoint({node, preview.sounds.Intern(pin), direction});
        CHECK(end.HasValue());
        return end ? Canvas().View().PanelToGraph(*end) : EmptySpot;
    }

    // 고른 노드가 type 하나인지다.
    bool Selected(StringView type) noexcept {
        const Name name = preview.sounds.Intern(type);
        return Canvas().Selection().Count() == 1 &&
               Holds(
                   *Canvas().Selection().begin(),
                   [name](const nodegraph::GraphNode& node) noexcept { return node.type == name; });
    }

    // node의 pin에 저장 값이 있는지다.
    bool HasValue(Guid node, StringView pin) noexcept {
        const Name name = preview.sounds.Intern(pin);
        return Holds(node, [name](const nodegraph::GraphNode& found) noexcept {
            return nodegraph::FindInputDefault(found, name) != nullptr;
        });
    }

private:
    bool Holds(Guid node, const auto& condition) noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        const nodegraph::GraphNode* found =
            graph != nullptr ? read.Value().View().FindNode(*graph, node) : nullptr;
        return found != nullptr && condition(*found);
    }
};

} // namespace

// 빈 자리에 놓기: Alt는 입력만, Shift는 노드의 핀 값, 그 밖에는 이어진 입력이다. 함께 누르면
// Alt가 먼저고, 여럿이면 Shift를 보지 않는다. 메뉴에는 그 에셋을 받는 노드만 있고 되돌리기 한
// 번으로 돌아온다.
TEST(EditorAudio_SoundGraphAssetDropOnGraph) {
    AssetDropScene scene("sound-asset-drop", "sound-asset-drop-engine");
    REQUIRE(scene.OpenGraph("/Game/Sounds/SG_AssetDrop"));
    const AssetDragItem clip[] = {ClipItem()};
    const AssetDragItem clips[] = {ClipItem(), ClipItem(LongId)};
    const AssetDragItem bank[] = {BankItem()};

    struct Row {
        Span<const AssetDragItem> items;
        ui::KeyChord keys;
        StringView hint;
        // 비면 메뉴 없이 입력만 놓는다.
        StringView node;
        StringView otherNode;
        usize edges;
        StringView selected;
    };
    const Row rows[] = {
        {clip, NoKeys, ConnectHint, ClipPlayer, BankPlayer, 1, ClipPlayer},
        {clip, Shift, ValueHint, ClipPlayer, BankPlayer, 0, ClipPlayer},
        {clip, Alt, InputHint, {}, {}, 0, "Sound.Input.Clip"},
        {clip, ShiftAlt, InputHint, {}, {}, 0, "Sound.Input.Clip"},
        {clips, NoKeys, ConnectManyHint, ClipArrayGet, ClipPlayer, 1, ClipArrayGet},
        {clips, Shift, ConnectManyHint, ClipArrayGet, ClipPlayer, 1, ClipArrayGet},
        {clips, Alt, InputHint, {}, {}, 0, "Sound.Input.ClipArray"},
        {bank, NoKeys, ConnectHint, BankPlayer, ClipPlayer, 1, BankPlayer},
        {bank, Shift, ValueHint, BankPlayer, ClipPlayer, 0, BankPlayer},
        {bank, Alt, InputHint, {}, {}, 0, "Sound.Input.WaveTableBank"},
    };
    const usize nodes = scene.NodeCount();
    const usize edges = scene.EdgeCount();
    const usize opened = scene.preview.sounds.Packages().Count();
    for (const Row& row : rows) {
        REQUIRE(scene.Drop(row.items, EmptySpot, row.keys, row.hint));
        if (row.node.IsEmpty()) {
            CHECK(scene.Canvas().OpenedActionMenu() == nullptr);
            REQUIRE(scene.Settle());
        } else {
            CHECK(scene.NodeCount() == nodes);
            CHECK(scene.Offers(row.node) && !scene.Offers(row.otherNode));
            CHECK(!scene.Offers("Sound.Gain"));
            REQUIRE(scene.Choose(row.node));
        }

        CHECK(scene.NodeCount() == nodes + 1 + row.edges);
        CHECK(scene.EdgeCount() == edges + row.edges);
        CHECK(scene.Selected(row.selected));
        CHECK(scene.window->Checker().State() == editor::SoundGraphCheckState::Valid);
        REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
        CHECK(scene.NodeCount() == nodes && scene.EdgeCount() == edges);
    }

    // 자동 검사는 읽은 패키지를 다시 닫는다.
    CHECK(scene.preview.sounds.Packages().Count() == opened);
}

// 핀 위에 놓기: 하나를 받는 핀은 값이 되고 배열 핀은 입력을 잇는다. 타입이 다르거나, 여럿이거나,
// 이어졌거나, 출력 핀이면 까닭을 보인다.
TEST(EditorAudio_SoundGraphAssetDropOnPin) {
    AssetDropScene scene("sound-asset-drop-pin", "sound-asset-drop-pin-engine");
    REQUIRE(scene.OpenGraph("/Game/Sounds/SG_AssetDropPin"));
    const AssetDragItem clip[] = {ClipItem()};
    const AssetDragItem clips[] = {ClipItem(), ClipItem(LongId)};
    const AssetDragItem bank[] = {BankItem()};
    const AssetDragItem patch[] = {PatchItem()};
    const Guid player = scene.AddNode("Clip Player (Mono)");
    REQUIRE(player != Guid{});
    const Vec2 clipPin = scene.PinPoint(player, "Clip");
    const usize nodes = scene.NodeCount();
    const usize edges = scene.EdgeCount();

    CHECK(scene.Rejects(bank, clipPin, "This pin does not take this type of asset"));
    CHECK(scene.Rejects(clips, clipPin, "This pin takes only one asset"));
    CHECK(scene.Rejects(patch, clipPin, "Patches cannot be placed on a pin"));
    CHECK(scene.Rejects(clip, scene.PinPoint(player, "Out 0", PinDirection::Output),
                        "Assets can only be placed on input pins"));
    CHECK(scene.Rejects(clip, scene.PinPoint(player, "Play"),
                        "This pin does not take this type of asset"));
    CHECK(!scene.HasValue(player, "Clip"));

    // 수식키는 핀에서 아무 뜻이 없다.
    REQUIRE(scene.Drop(clip, clipPin, Alt, "Set to {Name}") && scene.Settle());
    CHECK(scene.HasValue(player, "Clip"));
    CHECK(scene.NodeCount() == nodes && scene.EdgeCount() == edges);
    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(!scene.HasValue(player, "Clip"));
    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());

    // 배열 핀에는 하나도 배열 입력으로 잇는다. 이어진 뒤에는 하나를 받지 않고 여럿은 바꾼다.
    const Guid get = scene.AddNode("Get (Clip Array)");
    REQUIRE(get != Guid{});
    CHECK(scene.NodeCount() == nodes);
    REQUIRE(scene.Drop(clip, scene.PinPoint(get, "Array"), NoKeys,
                       "Connect a graph input with {Name}") &&
            scene.Settle());
    CHECK(scene.NodeCount() == nodes + 1 && scene.EdgeCount() == edges + 1);
    CHECK(scene.Selected("Sound.Input.ClipArray"));
    CHECK(scene.Rejects(clip, scene.PinPoint(get, "Array"), "This pin is already connected"));
    REQUIRE(scene.Drop(clips, scene.PinPoint(get, "Array"), NoKeys,
                       "Connect a graph input with {Name}") &&
            scene.Settle());
    CHECK(scene.NodeCount() == nodes + 2 && scene.EdgeCount() == edges + 1);
    REQUIRE(scene.Canvas().UndoEdit() && scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.NodeCount() == nodes && scene.EdgeCount() == edges);
}

// Patch는 노드가 되고 여럿이면 모두 고른 채 한 번에 놓인다. 읽지 못하는 Patch는 알림을 내고 문서를
// 바꾸지 않는다.
TEST(EditorAudio_SoundGraphAssetDropPatches) {
    AssetDropScene scene("sound-asset-drop-patch", "sound-asset-drop-patch-engine");
    REQUIRE(scene.OpenGraph("/Game/Sounds/SG_AssetDropPatch"));
    const usize nodes = scene.NodeCount();
    const usize opened = scene.preview.sounds.Packages().Count();
    const AssetDragItem patches[] = {PatchItem(), PatchItem(InnerPatchId)};
    REQUIRE(scene.Drop(patches, EmptySpot, NoKeys, "Add {Name}") && scene.Settle());
    CHECK(scene.NodeCount() == nodes + 2 && scene.Canvas().Selection().Count() == 2);
    CHECK(scene.window->Checker().State() == editor::SoundGraphCheckState::Valid);
    CHECK(scene.preview.sounds.Packages().Count() == opened);
    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.NodeCount() == nodes && !scene.Canvas().CanUndoEdit());

    const usize notices = scene.list->Count();
    const AssetDragItem missing[] = {PatchItem(MissingPatchId)};
    const auto drag = scene.Drag(missing);
    REQUIRE(drag);
    const ui::DragEvent event = scene.EventAt(drag, EmptySpot);
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(!scene.Canvas().OnDrop(event));
    CHECK(scene.NodeCount() == nodes && scene.list->Count() == notices + 1);
}

// Patch 창은 자기 자신과, 다른 Patch를 거쳐 자기를 부르는 Patch를 받지 않는다. 자기가 부르는 것은
// 받는다. 판정은 패키지를 열지 않는다.
TEST(EditorAudio_SoundGraphAssetDropRecursion) {
    constexpr StringView reason = "A patch cannot call itself";
    const AssetDragItem outer[] = {PatchItem()};
    const AssetDragItem inner[] = {PatchItem(InnerPatchId)};
    const AssetDragItem both[] = {PatchItem(InnerPatchId), PatchItem()};
    {
        AssetDropScene scene("sound-asset-drop-nested", "sound-asset-drop-nested-engine");
        REQUIRE(scene.MakeAssets());
        REQUIRE(scene.OpenWindow(FixedId(InnerPatchId), ObjectTypeIdOf<SoundGraphPatch>()) &&
                scene.Settle());
        const usize opened = scene.preview.sounds.Packages().Count();
        CHECK(scene.Rejects(inner, EmptySpot, reason));
        CHECK(scene.Rejects(outer, EmptySpot, reason));
        CHECK(scene.preview.sounds.Packages().Count() == opened);
    }

    AssetDropScene scene("sound-asset-drop-outer", "sound-asset-drop-outer-engine");
    REQUIRE(scene.MakeAssets());
    REQUIRE(scene.OpenWindow(FixedId(PatchId), ObjectTypeIdOf<SoundGraphPatch>()) &&
            scene.Settle());
    CHECK(scene.Rejects(outer, EmptySpot, reason));
    CHECK(scene.Rejects(both, EmptySpot, reason));
    const usize nodes = scene.NodeCount();
    REQUIRE(scene.Drop(inner, EmptySpot, NoKeys, "Add {Name}") && scene.Settle());
    CHECK(scene.NodeCount() == nodes + 1);

    // 저장하지 않은 편집으로 자기를 부르게 된 것은 끌 때는 모르고 놓을 때 막는다.
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(sounds.Packages().Open(FixedId(InnerPatchId)));
    REQUIRE(sounds.Write<SoundGraphPatch>(
        InnerPatchId, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
            return sounds.FillPatch(patch.document, 1.0f, PatchId);
        }));
    const auto drag = scene.Drag(inner);
    REQUIRE(drag);
    const usize notices = scene.list->Count();
    const ui::DragEvent event = scene.EventAt(drag, EmptySpot);
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(!scene.Canvas().OnDrop(event));
    CHECK(scene.NodeCount() == nodes + 1 && scene.list->Count() == notices + 1);
}

// 끄는 사이 그 Patch가 저장되어 이 Patch를 부르게 되면 앞 판정을 쓰지 않는다.
TEST(EditorAudio_SoundGraphAssetDropRecursionFollowsIndex) {
    AssetDropScene scene("sound-asset-drop-late", "sound-asset-drop-late-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.MakeAssets() && sounds.MakePatch(LatePatchPath, LatePatchId, 1.0f));
    REQUIRE(scene.OpenWindow(FixedId(LatePatchId), ObjectTypeIdOf<SoundGraphPatch>()) &&
            scene.Settle());
    const AssetDragItem patch[] = {PatchItem()};
    const auto drag = scene.Drag(patch);
    REQUIRE(drag);
    const ui::DragEvent event = scene.EventAt(drag, EmptySpot);
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    REQUIRE(sounds.Packages().Open(FixedId(PatchId)) &&
            sounds.Write<SoundGraphPatch>(
                PatchId,
                [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& value) noexcept {
                    return sounds.FillPatch(value.document, 1.0f, LatePatchId);
                }) &&
            sounds.Save(PatchId));
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(!scene.Canvas().OnDrop(event));
}

// 배열 하나에 담을 수 없는 개수는 받지 않는다. 메뉴가 열린 동안 다른 끌기를 판정해도 메뉴는 처음
// 놓은 에셋을 놓는다.
TEST(EditorAudio_SoundGraphAssetDropKeepsMenuAssets) {
    AssetDropScene scene("sound-asset-drop-menu", "sound-asset-drop-menu-engine");
    REQUIRE(scene.OpenGraph("/Game/Sounds/SG_AssetDropMenu"));
    Array<AssetDragItem> many(scene.allocator);
    for (usize at = 0; at <= soundgraph::MaxSoundGraphArray; ++at) {
        REQUIRE(many.TryPushBack(ClipItem()));
    }

    CHECK(scene.Rejects(many.View(), EmptySpot, "Too many assets for one array"));
    const AssetDragItem clip[] = {ClipItem()};
    const AssetDragItem bank[] = {BankItem()};
    REQUIRE(scene.Drop(clip, EmptySpot, NoKeys, ConnectHint));
    const auto other = scene.Drag(bank);
    REQUIRE(other);
    CHECK(scene.Canvas().OnDragOver(scene.EventAt(other, EmptySpot)) == ui::DragOverReply::Accept);
    REQUIRE(scene.Choose(ClipPlayer));
    CHECK(scene.Selected(ClipPlayer));
    CHECK(scene.window->Checker().State() == editor::SoundGraphCheckState::Valid);
}

// 폴더, 다른 타입, 섞인 타입은 까닭을 보인다. 끌기가 나가면 표시가 돌아온다. 읽기 전용이거나 창을
// 닫은 뒤에는 받지 않는다.
TEST(EditorAudio_SoundGraphAssetDropRejects) {
    AssetDropScene scene("sound-asset-drop-reject", "sound-asset-drop-reject-engine");
    REQUIRE(scene.OpenGraph("/Game/Sounds/SG_AssetDropReject"));
    constexpr StringView folderReason = "Folders cannot be placed in a sound graph";
    constexpr StringView typeReason = "Only sound clips, wave table banks and sound graph patches "
                                      "can be placed in a sound graph";
    constexpr StringView mixedReason = "Place assets of one type at a time";
    const AssetDragItem clip[] = {ClipItem()};
    const AssetDragItem folder[] = {ClipItem(), {.path = "/Game/Sounds"}};
    const AssetDragItem graph[] = {Item(GraphId, ObjectTypeIdOf<SoundGraph>())};
    const AssetDragItem withLine[] = {ClipItem(), Item(LineId, ObjectTypeIdOf<DialogueLine>())};
    const AssetDragItem mixed[] = {ClipItem(), BankItem()};
    const AssetDragItem withPatch[] = {PatchItem(), ClipItem()};
    CHECK(scene.Rejects(folder, EmptySpot, folderReason));
    CHECK(scene.Rejects(graph, EmptySpot, typeReason));
    CHECK(scene.Rejects(withLine, EmptySpot, typeReason));
    CHECK(scene.Rejects(mixed, EmptySpot, mixedReason));
    CHECK(scene.Rejects(withPatch, EmptySpot, mixedReason));

    const auto drag = scene.Drag(clip);
    REQUIRE(drag);
    const ui::DragEvent event = scene.EventAt(drag, EmptySpot);
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    scene.Canvas().OnDragLeave(event);
    CHECK(drag->Verdict() == ui::DragOverReply::Unhandled);
    CHECK(drag->ShownText().SourcePattern() == "Dragged");

    auto document = scene.editing.OpenDocument(scene.asset);
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    REQUIRE(scene.Settle());
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!scene.Canvas().OnDrop(event));
    document.Value()->SetReadOnly(false);
    REQUIRE(scene.Settle());
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);

    // 메뉴를 연 채 창이 닫혀도 고른 노드를 놓지 않는다.
    REQUIRE(scene.Canvas().OnDrop(event));
    CHECK(scene.Canvas().OpenedActionMenu() != nullptr);
    scene.content.release.Execute();
    scene.content.release = {};
    (void)scene.Choose(ClipPlayer);
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!scene.Canvas().OnDrop(event));
    CHECK(scene.Paint());
}

} // namespace sound_graph_editor_asset_drop_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
