#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <GraphView/GraphNodeElement.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <UiFramework/Application/Commands.h>

// clip 핀의 에셋 칸 시험이다(Docs/Design/AudioSystem 3.60a.8절): Asset Browser에서 고른 clip을 Use
// Selected로 넣고, 저장 값, 재생, 되돌리기, 읽기 전용을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_asset_pin_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

namespace {

constexpr StringView ClipPin = "Clip";
// 에셋 칸 줄의 단추 순서다(콤보, Use Selected, 찾아가기).
constexpr usize UseSelectedChild = 1;
constexpr usize BrowseChild = 2;

// 고른 에셋 하나를 주는 Asset Browser다.
class PickedBrowser final : public editor::AssetBrowsingProvider {
public:
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryPushBack(selected);
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        shown = assets[0];
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    AssetId selected{};
    AssetId shown{};
};

struct AssetPinScene : WindowScene {
    using WindowScene::WindowScene;

    ~AssetPinScene() noexcept {
        browsing.RemoveProvider(browser);
    }

    // clip과 Patch를 만들고 새 그래프에 Clip Player 노드를 둔다.
    bool OpenWithPlayer(StringView path) noexcept {
        SoundScene& sounds = preview.sounds;
        if (!ready || !Register() || !sounds.MakeClip(ClickPath, ClickId, ClickFrames) ||
            !sounds.MakePatch(PatchPath, PatchId, 1.0f) ||
            !browsing.AddProvider(browser, nullptr, "AssetBrowser") || !OpenNew(path) ||
            !AddFromMenu("Clip Player (Mono)") || !Settle() || Canvas().Selection().Count() != 1) {
            return false;
        }

        // 칸의 단추가 모두 그래프 안에 보이게 한다.
        player = *Canvas().Selection().begin();
        return Canvas().JumpToNode(player) && Settle();
    }

    // clip 핀의 에셋 칸이다(없으면 null).
    editor::InspectorAssetEntryBox* Field() noexcept {
        const editor::GraphNodeElement* node = Canvas().FindNodeElement(player);
        const Name pin = preview.sounds.Intern(ClipPin);
        for (usize at = 0; node != nullptr && at < node->Content().inputs.Size(); ++at) {
            ui::Element* value = node->PinValueEditorAt(at);
            if (node->Content().inputs[at].key == pin && value != nullptr &&
                value->ChildCount() == 1) {
                return ui::ElementCast<editor::InspectorAssetEntryBox>(value->ChildAt(0));
            }
        }

        return nullptr;
    }

    // 칸 줄의 at번째 단추를 누른다.
    bool Press(usize at) noexcept {
        editor::InspectorAssetEntryBox* field = Field();
        if (field == nullptr) {
            return false;
        }

        const ui::Geometry& geometry = field->ChildAt(0)->ChildAt(at)->GetGeometry();
        const Vec2 point = geometry.render.Apply(geometry.size * 0.5f);
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            ui::PointerEvent event{type, point};
            event.button = input::MouseButton::Left;
            if (!app.RoutePointer(event)) {
                return false;
            }
        }

        return Settle();
    }

    // clip 핀에 저장된 에셋이다(저장 값이 없으면 null).
    AssetId StoredClip() noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        const nodegraph::GraphNode* node =
            graph != nullptr ? read.Value().View().FindNode(*graph, player) : nullptr;
        const nodegraph::PinValueEntry* entry =
            node != nullptr ? nodegraph::FindInputDefault(*node, preview.sounds.Intern(ClipPin))
                            : nullptr;
        if (entry == nullptr) {
            return {};
        }

        auto reader =
            nodegraph::NodePropertyReader::Open(allocator, entry->value.bytes.View(),
                                                GeneratedType<soundgraph::SoundPinValue>::Schema());
        auto clip = reader ? reader.Value().ReadGuid("clipAsset", Guid{})
                           : Result<Guid>::Failure(reader.Error());
        return AssetId{clip ? clip.Value() : Guid{}};
    }

    PickedBrowser browser;
    Guid player{};
};

} // namespace

// Use Selected는 clip만 받는다. 고른 clip은 저장되고 오류 없이 재생되며, 되돌리기 한 번으로
// 사라진다. 찾아가기는 그 clip을 보인다.
TEST(EditorAudio_SoundGraphClipPinPicksAsset) {
    AssetPinScene scene("sound-asset-pin", "sound-asset-pin-engine");
    REQUIRE(scene.OpenWithPlayer("/Game/Sounds/SG_AssetPin"));
    REQUIRE(scene.Field() != nullptr);
    CHECK(scene.StoredClip().IsNull());

    // Patch는 clip 핀에 맞지 않는다.
    scene.browser.selected = FixedId(PatchId);
    REQUIRE(scene.Press(UseSelectedChild));
    CHECK(scene.StoredClip().IsNull());

    scene.browser.selected = FixedId(ClickId);
    REQUIRE(scene.Press(UseSelectedChild));
    CHECK(scene.StoredClip() == FixedId(ClickId));
    CHECK(scene.window->Checker().State() == editor::SoundGraphCheckState::Valid);
    REQUIRE(scene.Press(BrowseChild));
    CHECK(scene.browser.shown == FixedId(ClickId));
    REQUIRE(scene.content.commands->Execute(editor::SoundGraphEditorPlayCommand));
    CHECK(scene.preview.player.IsPlaying(scene.asset));
    // 재생하는 동안에는 창이 늘 프레임을 부른다.
    scene.preview.player.Stop();

    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.StoredClip().IsNull() && scene.Field() != nullptr);
}

// 읽기 전용이면 칸은 보이지만 고칠 수 없다. 창을 놓은 뒤에는 칸이 없다.
TEST(EditorAudio_SoundGraphClipPinReadOnly) {
    AssetPinScene scene("sound-asset-pin-read", "sound-asset-pin-read-engine");
    REQUIRE(scene.OpenWithPlayer("/Game/Sounds/SG_AssetPinRead"));
    auto document = scene.editing.OpenDocument(scene.asset);
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    REQUIRE(scene.Settle());
    editor::InspectorAssetEntryBox* field = scene.Field();
    REQUIRE(field != nullptr);
    CHECK(!field->ChildAt(0)->ChildAt(UseSelectedChild)->IsEnabled());
    scene.browser.selected = FixedId(ClickId);
    (void)scene.Press(UseSelectedChild);
    CHECK(scene.StoredClip().IsNull());
    document.Value()->SetReadOnly(false);
    REQUIRE(scene.Settle() && scene.Field() != nullptr);
    CHECK(scene.Field()->ChildAt(0)->ChildAt(UseSelectedChild)->IsEnabled());

    scene.content.release.Execute();
    scene.content.release = {};
    REQUIRE(scene.Paint());
    CHECK(scene.Canvas().NodeElementCount() == 0);
}

} // namespace sound_graph_editor_asset_pin_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
