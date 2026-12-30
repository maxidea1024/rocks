#include "../Private/SoundPreviewMenu.h"
#include "SoundPreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 사운드 미리듣기가 화면에 내는 글 시험이다(Docs/Design/AudioSystem 3.60.5절): 문맥 메뉴의 Play·
// Restart·Stop 줄과 재생하지 못한 까닭 알림. 글자 모양은 보지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_preview_ui_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;
using sound_preview_test::PreviewScene;

namespace {

constexpr Vec2 PreviewUiArea{800, 600};
constexpr float PreviewGlyphAdvance = 7.0f;

// byte마다 폭이 같은 시험 셰이퍼다.
class PreviewTestShaper final : public ui::TextShaper {
public:
    explicit PreviewTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = PreviewGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 알림 목록과 메뉴 기준을 단 Application이다. 장면의 알림 서비스를 목록에 잇는다.
struct PreviewUi {
    PreviewUi(Allocator& allocatorIn, editor::EditorNotifications& service) noexcept
        : allocator(allocatorIn), notifications(service), app(allocatorIn) {
        auto madeShaper = SharedPtr<PreviewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto menuAnchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
        if (!madeShaper || !overlay || !menuAnchor) {
            return;
        }

        shaper = madeShaper.Value();
        root = overlay.Value();
        anchor = menuAnchor.Value();
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !root->TryAddSlot(anchor, 0) || !root->TryAddSlot(made.Value(), 1)) {
            return;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        ready = app.UpdatePaintCache(ui::Geometry::Root(PreviewUiArea, {}), 1).IsOk();
    }

    ~PreviewUi() noexcept {
        notifications.Detach();
    }

    // 마지막 알림의 두 줄이 이 글인지다. 알림 수도 함께 본다.
    bool LastNoticeIs(usize count, StringView text, StringView subText) const noexcept {
        if (list->Count() != count || count == 0) {
            return false;
        }

        const ui::NotificationItem* item = list->Item(count - 1);
        return item->TextElement()->GetText() == text &&
               item->SubTextLabel()->GetText() == subText &&
               item->GetCompletionState() == ui::NotificationCompletionState::Fail;
    }

    // 고른 에셋으로 묶음을 채운다. rows는 Play·Restart 줄과 Stop 줄이다.
    bool FillMenu(editor::SoundPreviewPlayer& player, Span<const AssetId> selected) noexcept {
        play = nullptr;
        stop = nullptr;
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *anchor);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), anchor.Get());
        editor::AssetContextMenuContext assets;
        assets.assets = selected;
        editor::MenuFillContext fill;
        if (!fill.Add(assets) || !editor::FillSoundPreviewMenu(player, menu, fill)) {
            return false;
        }

        auto made = menu.MakePanel();
        if (!made) {
            return false;
        }

        panel = made.Value();
        for (usize index = 0; index < panel->ChildCount(); ++index) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
            if (row != nullptr) {
                (play == nullptr ? play : stop) = row;
            }
        }

        return play != nullptr && stop != nullptr;
    }

    // 채운 두 줄의 글과 켜짐이다.
    bool RowsAre(StringView playText, bool canPlay, StringView stopText,
                 bool canStop) const noexcept {
        return play->LabelText() == playText && play->IsEnabled() == canPlay &&
               stop->LabelText() == stopText && stop->IsEnabled() == canStop;
    }

    Allocator& allocator;
    editor::EditorNotifications& notifications;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::MenuAnchor> anchor;
    SharedPtr<ui::NotificationList> list;
    SharedPtr<ui::MenuPanel> panel;
    ui::MenuRow* play = nullptr;
    ui::MenuRow* stop = nullptr;
    bool ready = false;
};

// 엔진 묶음에서 늘 시작에 실패하는 모듈이다.
class PreviewBrokenModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

const ModuleEntry& PreviewBrokenEntry() noexcept {
    static constexpr ModuleEntry entry =
        detail::MakeModuleEntry<PreviewBrokenModule>("PreviewBroken");
    return entry;
}

constexpr ModuleTableRow PreviewBrokenRows[] = {
    {"PreviewBroken", &PreviewBrokenEntry, nullptr, 0, LoadingPhase::Default},
};

} // namespace

// 메뉴 두 줄이다(UE AssetDefinition_SoundBase "Playback"): 재생 전에는 Play와 꺼진 Stop, 고른 것이
// 재생 중이면 Restart와 Stop, 다른 것이 재생 중이면 그 이름의 Stop이다. 여럿을 고르면 Play가
// 꺼진다. 에셋 문맥이 없으면 NotFound다.
TEST(EditorAudio_PreviewMenuRows) {
    PreviewScene scene("sound-preview-rows", "sound-preview-rows-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    PreviewUi ui(scene.sounds.env.allocator, scene.notifications);
    REQUIRE(ui.ready);
    const AssetId one[] = {FixedId(LongId)};
    const AssetId other[] = {FixedId(ClickId)};
    const AssetId both[] = {FixedId(LongId), FixedId(ClickId)};
    REQUIRE(ui.FillMenu(scene.player, one));
    CHECK(ui.RowsAre("Play", true, "Stop", false));
    REQUIRE(ui.FillMenu(scene.player, both));
    CHECK(ui.RowsAre("Play", false, "Stop", false));

    scene.player.Play(FixedId(LongId));
    REQUIRE(ui.FillMenu(scene.player, one));
    CHECK(ui.RowsAre("Restart", true, "Stop", true));
    REQUIRE(ui.FillMenu(scene.player, other));
    CHECK(ui.RowsAre("Play", true, "Stop (Long)", true));
    REQUIRE(ui.FillMenu(scene.player, both));
    CHECK(ui.RowsAre("Play", false, "Stop (Long)", true));
    scene.player.Stop();
    CHECK(ui.list->Count() == 0);

    auto context = ui::MenuContext::ForElement(ui.allocator, *ui.root, ui.shaper, *ui.anchor);
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), ui.anchor.Get());
    CHECK(editor::FillSoundPreviewMenu(scene.player, menu, {}).Error() == ErrorCode::NotFound);
}

// 재생하지 못하면 까닭을 알린다: 음성 없는 대사, 장치 없음.
TEST(EditorAudio_PreviewNotices) {
    PreviewScene scene("sound-preview-notice", "sound-preview-notice-engine", false);
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames) &&
            scene.sounds.MakeLine({0}));
    PreviewUi ui(scene.sounds.env.allocator, scene.notifications);
    REQUIRE(ui.ready);
    scene.player.Play(FixedId(LineId));
    CHECK(ui.LastNoticeIs(1, "Line could not be played",
                          "Line has no sound clip in its dialogue contexts"));

    scene.player.Play(FixedId(LongId));
    REQUIRE(scene.RunUntilIdle());
    CHECK(ui.LastNoticeIs(2, "Long could not be played", "There is no audio output device"));
}

// 준비 단계의 까닭마다 문구가 있다: 사운드가 아닌 에셋, 없는 에셋, 그래프 오류, 빠진 참조. 성공한
// 재생은 알리지 않는다.
TEST(EditorAudio_PreviewPrepareNotices) {
    PreviewScene scene("sound-preview-prepare", "sound-preview-prepare-engine");
    REQUIRE(scene.ready && scene.sounds.MakeGraph());
    REQUIRE(scene.sounds.MakeClip(LongPath, LongId, ClickFrames) &&
            scene.sounds.MakeLine({LongId}));
    PreviewUi ui(scene.sounds.env.allocator, scene.notifications);
    REQUIRE(ui.ready);
    scene.player.Play(FixedId(GraphId));
    CHECK(scene.player.IsPlaying(FixedId(GraphId)) && ui.list->Count() == 0);

    scene.player.Play(FixedId(PatchId));
    CHECK(scene.player.Playing() == AssetId{});
    CHECK(ui.LastNoticeIs(1, "Patch could not be played", "Patch is not a sound"));

    scene.player.Play(FixedId(NowhereId));
    REQUIRE(ui.list->Count() == 2);
    CHECK(StringView(ui.list->Item(1)->SubTextLabel()->GetText())
              .EndsWith("could not be read (NotFound)"));

    REQUIRE(scene.sounds.Packages().Open(FixedId(GraphId)));
    REQUIRE(scene.sounds.Write<SoundGraph>(
        GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
            return scene.sounds.FillGraph(graph.document, false);
        }));
    scene.player.Play(FixedId(GraphId));
    REQUIRE(ui.list->Count() == 3);
    CHECK(StringView(ui.list->Item(2)->SubTextLabel()->GetText()).StartsWith("Graph has errors: "));

    editor::AssetOperationReport report(ui.allocator);
    REQUIRE(scene.sounds.scene.session.Delete(LongPath, editor::AssetDeleteMode::Force, report));
    scene.player.Play(FixedId(LineId));
    CHECK(
        ui.LastNoticeIs(4, "Line could not be played", "Line refers to an asset that is missing"));
}

// 엔진을 만들지 못하면 알리고, 원인이 사라진 다음 재생은 새로 만들어 성공한다.
TEST(EditorAudio_PreviewEngineRetry) {
    PreviewScene scene("sound-preview-retry", "sound-preview-retry-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    PreviewUi ui(scene.sounds.env.allocator, scene.notifications);
    REQUIRE(ui.ready);
    auto broken = ModuleLoader::TryCreate(ui.allocator, ModuleTable(PreviewBrokenRows));
    REQUIRE(broken);
    scene.player.Attach({.extensions = scene.extensions,
                         .notifications = scene.notifications,
                         .modules = *broken.Value()});
    scene.player.Play(FixedId(LongId));
    CHECK(scene.player.Audio() == nullptr && scene.player.Playing() == AssetId{});
    CHECK(!scene.player.NeedsFrames());
    CHECK(ui.LastNoticeIs(1, "Long could not be played",
                          "The preview audio engine could not start (Unsupported)"));

    scene.player.Attach({.extensions = scene.extensions,
                         .notifications = scene.notifications,
                         .modules = test::ProcessModules()});
    scene.player.Play(FixedId(LongId));
    CHECK(scene.player.Audio() != nullptr && scene.player.IsPlaying(FixedId(LongId)));
    CHECK(ui.list->Count() == 1);
    scene.player.CloseSession();
}

} // namespace sound_preview_ui_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
