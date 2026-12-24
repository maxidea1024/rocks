#include "../../InputActions/Tests/InputAssetScene.h"

#include <AudioAssets/SoundSubtitles.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <Object/NativeClass.h>
#include <SubtitleUi/SubtitleDisplaySubsystem.h>
#include <SubtitleUi/SubtitleUi.module.generated.h>
#include <SubtitleUi/SubtitleUiSettings.generated.h>
#include <SubtitleUi/SubtitleUiSettings.h>
#include <SubtitleUi/SubtitleWidget.generated.h>
#include <SubtitleUi/SubtitleWidget.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiScreens/Screen.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>

// 자막 표시 시험이다(Docs/Design/AudioSystem 3.59.4절). 자막은 SubtitleWorldSubsystem::Show로
// 띄우고 가짜 창 호스트와 고정 폭 셰이퍼로 화면을 만든다. 보이는 글자는 붙은 SubtitleWidget의 하위
// Widget에서 읽는다.

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::subtitle_ui_test {

namespace {

constexpr uint32 ViewportWidth = 1280;
constexpr uint32 ViewportHeight = 720;
constexpr uint32 PumpLimit = 64;
// 쿠킹 장면의 패키지 id다(오름차순 — InputAssetScene 규칙). 경로는 `/Game/P<10진 id>`다.
constexpr uint64 StyleSheetLow = 38;
constexpr uint64 StyledWidgetLow = 39;
constexpr uint64 CustomWidgetLow = 40;
constexpr uint64 PlainWidgetLow = 41;
constexpr uint64 RefusingWidgetLow = 42;

class IdleViewportHost final : public GameViewportHost {
public:
    Result<void> SetCursorVisible(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> LockPointer(float, float) noexcept override {
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
    }

    Result<void> FocusViewport() noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetCursorPosition(float, float) noexcept override {
        return Result<void>::Success();
    }
};

// 글자마다 고정 폭인 시험 글꼴 서비스다.
class FixedShaper final : public ui::TextShaper {
public:
    explicit FixedShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& words, float size) noexcept override {
        TextPersistentView view;
        if (auto got = words.TryGetPersistentForm(view); !got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 0; index < view.source.ByteCount(); ++index) {
            if (auto added = clusters.TryPushBack({.byteEnd = index + 1, .advance = 7}); !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size + 4, false);
    }

private:
    Allocator& allocator_;
};

// 트리를 만들지 못하는 자막 화면이다. attempts는 초기화를 해 본 수다.
class RefusingSubtitles final : public SubtitleWidget {
    ROCKS_NATIVE_TYPE(RefusingSubtitles, rocks::SubtitleWidget, 0x7c1e52d94ab3f068ull,
                      0xa4d0936be27f5c11ull)

public:
    explicit RefusingSubtitles(Allocator& allocator) noexcept : SubtitleWidget(allocator) {
    }

    static inline uint32 attempts = 0;

protected:
    Result<void> OnInitializeTree(ObjectRegistry&) noexcept override {
        ++attempts;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

Result<void> RegisterRefusingSubtitles(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<RefusingSubtitles>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

// 자막 표시가 남긴 Error 수다.
class SubtitleErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level == LogLevel::Error && event.category == "SubtitleUi" ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 count = 0;
};

LogSystemConfig ManualLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Warning;
    return config;
}

const EngineSubsystemType DisplayEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};

// 창 하나를 붙인 엔진이다.
struct DisplayEngine {
    explicit DisplayEngine(config::ConfigContext* settings = nullptr) noexcept
        : viewport(allocator, host) {
        config.modules = &test::ProcessModules();
        config.subsystems = DisplayEngineSubsystems;
        config.settings = settings;
        config.registerTypes = &RegisterRefusingSubtitles;
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    }

    bool Start(bool withShaper = true) noexcept {
        auto made = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        engine = Move(made.Value());
        if (!engine->Initialize(config) || !viewport.Create() ||
            !viewport.Resize(ViewportWidth, ViewportHeight, 1.0f) ||
            !Viewports().Attach(viewport)) {
            return false;
        }

        return !withShaper || GiveShaper();
    }

    bool GiveShaper() noexcept {
        auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        Viewports().SetTextShaper(SharedPtr<ui::TextShaper>(Move(shaper.Value())));
        return true;
    }

    ~DisplayEngine() {
        if (engine) {
            Viewports().Detach();
            CHECK(engine->Shutdown());
        }

        engine.Reset();
        // 남은 요청의 callback(엔진 allocator로 만든)은 Cancelled로 다음 Pump에서 놓인다.
        if (assets != nullptr) {
            CHECK(assets->Pump());
        }
    }

    GameViewportUiSubsystem& Viewports() const noexcept {
        return *engine->GetSubsystem<GameViewportUiSubsystem>();
    }

    void UseAssets(AssetManager& manager) noexcept {
        assets = &manager;
        Viewports().SetInputAssets(&manager);
    }

    bool Frames(uint32 count = 2) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!engine->RunFrame()) {
                return false;
            }
        }

        return true;
    }

    // 로더를 끝까지 돌린다(Pump마다 한 단계씩 나아간다).
    bool PumpAssets() noexcept {
        for (uint32 round = 0; round < PumpLimit; ++round) {
            if (!assets->Pump()) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    IdleViewportHost host;
    GameViewportUi viewport;
    AssetManager* assets = nullptr;
    EngineConfig config;
    UniquePtr<Engine> engine;
};

// 자막 목록과 표시가 있는 게임 World 하나다.
struct DisplayWorld {
    explicit DisplayWorld(DisplayEngine& fixture, StringView name = "SubtitleDisplayTest") noexcept
        : fixture(fixture) {
        // 순서는 선택 의존이 정한다(목록 순서와 무관).
        subsystems[0] = SubtitleDisplaySubsystem::Type();
        subsystems[1] = SubtitleWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = name;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        desc.kind = WorldKind::Game;
        desc.beginPlay = true;
        auto created = fixture.engine->CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        subtitles = world != nullptr ? world->GetSubsystem<SubtitleWorldSubsystem>() : nullptr;
        display = world != nullptr ? world->GetSubsystem<SubtitleDisplaySubsystem>() : nullptr;
    }

    bool Ready() const noexcept {
        return subtitles != nullptr && display != nullptr;
    }

    SubtitleHandle Show(const char* words, SubtitleType type = SubtitleType::Subtitle,
                        float priority = DefaultSubtitlePriority) noexcept {
        SubtitleValue value;
        value.text = Text::FromValue(words);
        value.type = type;
        value.priority = priority;
        auto shown = subtitles->Show(Move(value));
        return shown ? shown.Value() : SubtitleHandle{};
    }

    // 붙은 화면에서 name 글자 칸이 expected를 보이는지다(nullptr이면 접혔어야 한다). 배경이 있으면
    // 글자와 함께 보이거나 접혀야 한다.
    bool Draws(const char* expected, StringView name = "dialogueText",
               StringView background = "dialogueBorder") noexcept {
        const ObjectHandle handle = display->DisplayedWidget();
        if (handle.IsNull()) {
            return expected == nullptr;
        }

        ObjectRegistry& objects = fixture.engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto screen = objects.Resolve<ui::UserWidget>(access, handle);
        if (!screen) {
            return false;
        }

        auto tree = objects.Resolve<ui::WidgetTree>(access, screen.Value().Get().Value()->Tree());
        if (!tree) {
            return false;
        }

        auto found = tree.Value().Get().Value()->FindWidget(objects, name);
        if (!found) {
            return expected == nullptr;
        }

        auto label = objects.Resolve<ui::TextLabelWidget>(access, found.Value());
        if (!label) {
            return false;
        }

        const ui::Visibility wanted =
            expected != nullptr ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
        const ui::TextLabelWidget& line = *label.Value().Get().Value();
        if (line.GetVisibility() != wanted ||
            (expected != nullptr && !line.GetText().IsIdentical(Text::FromValue(expected)))) {
            return false;
        }

        auto frame = tree.Value().Get().Value()->FindWidget(objects, background);
        if (!frame) {
            return true;
        }

        auto border = objects.Resolve<ui::BorderWidget>(access, frame.Value());
        return border && border.Value().Get().Value()->GetVisibility() == wanted;
    }

    // 화면을 그려 배치한 뒤 대사 글자 칸의 크기(UI 좌표)를 돌려준다. 읽지 못하면 0이다.
    Vec2 DialogueSize() noexcept {
        // 배치에서 바뀐 줄 수는 다음 배치의 크기에 반영된다.
        for (uint32 pass = 0; pass < 2; ++pass) {
            ui::UiDrawBuffer buffer(fixture.allocator);
            const ui::UiWindowSurfaceId window{.handle = {.index = 2, .generation = 1}};
            if (!fixture.viewport.Record(window, buffer)) {
                return {};
            }
        }

        ObjectRegistry& objects = fixture.engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto screen = objects.Resolve<ui::UserWidget>(access, display->DisplayedWidget());
        if (!screen) {
            return {};
        }

        auto tree = objects.Resolve<ui::WidgetTree>(access, screen.Value().Get().Value()->Tree());
        if (!tree) {
            return {};
        }

        auto found = tree.Value().Get().Value()->FindWidget(objects, "dialogueText");
        if (!found) {
            return {};
        }

        auto label = objects.Resolve<ui::TextLabelWidget>(access, found.Value());
        if (!label) {
            return {};
        }

        auto geometry = label.Value().Get().Value()->GetCachedGeometry();
        return geometry ? geometry.Value().size : Vec2{};
    }

    // 지금 붙은 화면이 widget인지다.
    bool UsesWidget(ObjectHandle widget) const noexcept {
        return !widget.IsNull() && display->DisplayedWidget() == widget;
    }

    DisplayEngine& fixture;
    WorldSubsystemType subsystems[2];
    World* world = nullptr;
    SubtitleWorldSubsystem* subtitles = nullptr;
    SubtitleDisplaySubsystem* display = nullptr;
};

// 아직 붙지 않은 자막 화면(기본은 SubtitleWidget의 기본 트리)을 엔진 Registry에 만든다.
template <class T = SubtitleWidget>
Result<RootRef<T>> MakeWidget(DisplayEngine& fixture) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    return objects.NewObject<T>(objects.OwnerAccess(), ObjectTypeIdOf<T>());
}

// id 패키지에 글자 하나를 root로 두고 controller를 쓰는 WidgetAsset을 만든다.
bool AddWidgetAsset(input_asset_test::InputAssetScene& scene, uint64 id, StringView textName,
                    ClassRef<ui::UserWidget> controller) noexcept {
    const ObjectHandle asset = scene.AddAsset<ui::WidgetAsset>(id);
    ObjectRegistry& source = scene.Source();
    const auto access = source.OwnerAccess();
    ObjectAccessScope scope(access);
    auto design = source.ResolveForWrite<ui::WidgetAsset>(access, asset);
    if (!design) {
        return false;
    }

    ui::WidgetAsset& value = *design.Value().Get().Value();
    value.SetController(controller);
    if (!value.Initialize(source)) {
        return false;
    }

    auto tree = source.ResolveForWrite<ui::WidgetTree>(access, value.Tree());
    if (!tree) {
        return false;
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    auto label =
        widgets.ConstructWidget(source, GeneratedType<ui::TextLabelWidget>::Id(), textName);
    return label && widgets.SetRoot(source, label.Value().Handle());
}

// AddWidgetAsset과 같되 글자 옆에 스타일 시트 sheet를 쓰는 서식 텍스트를 둔 자막 화면이다.
bool AddStyledWidgetAsset(input_asset_test::InputAssetScene& scene, uint64 id,
                          uint64 sheet) noexcept {
    ObjectRegistry& source = scene.Source();
    const auto access = source.OwnerAccess();
    ObjectAccessScope scope(access);
    auto design =
        source.ResolveForWrite<ui::WidgetAsset>(access, scene.AddAsset<ui::WidgetAsset>(id));
    if (!design) {
        return false;
    }

    ui::WidgetAsset& value = *design.Value().Get().Value();
    value.SetController(ClassRef<ui::UserWidget>::Of<SubtitleWidget>());
    if (!value.Initialize(source)) {
        return false;
    }

    auto tree = source.ResolveForWrite<ui::WidgetTree>(access, value.Tree());
    if (!tree) {
        return false;
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    auto root = widgets.ConstructWidget(source, GeneratedType<ui::OverlayWidget>::Id(), "root");
    auto label =
        widgets.ConstructWidget(source, GeneratedType<ui::TextLabelWidget>::Id(), "dialogueText");
    auto rich =
        widgets.ConstructWidget(source, GeneratedType<ui::RichTextBlockWidget>::Id(), "hint");
    if (!root || !label || !rich || !widgets.SetRoot(source, root.Value().Handle())) {
        return false;
    }

    auto panel = source.ResolveForWrite<ui::OverlayWidget>(access, root.Value().Handle());
    auto text = source.ResolveForWrite<ui::RichTextBlockWidget>(access, rich.Value().Handle());
    return panel && text &&
           text.Value().Get().Value()->SetStyleSheetAsset(asset_test::FixedId(sheet)) &&
           panel.Value().Get().Value()->AddChild(source, label.Value().Handle()) &&
           panel.Value().Get().Value()->AddChild(source, rich.Value().Handle());
}

// 자막 Widget 설정과 audio.* CVar가 있는 설정 문맥이다.
struct DisplaySettings {
    explicit DisplaySettings(StringView game) noexcept : config(test::config::DevelopmentRules()) {
        config::ConfigContext& context = config.Context();
        ready =
            GeneratedType<SubtitleUiSettings>::Register(config.types).IsOk() &&
            RegisterSubtitleUiSettings(context).IsOk() &&
            RegisterEngineAudioSettings(context).IsOk() &&
            context.AddLayerText(config::ConfigLayer::Project, "Game.json5", "Game", "<test>", game)
                .IsOk() &&
            static_cast<bool>(context.Sync()) && static_cast<bool>(context.CompleteStartup());
    }

    test::config::ConfigFixture config;
    bool ready = false;
};

} // namespace

// 자막이 없으면 화면을 만들지 않는다. 종류마다 자기 칸에 뜨고 지며, 한 번 만든 화면은 남는다.
TEST(SubtitleUi_LinesFollowTypes) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(fixture.Frames());
    CHECK(scope.display->DisplayedWidget().IsNull());
    CHECK(fixture.Viewports().WidgetCount() == 0);

    const SubtitleHandle line = scope.Show("Halt!");
    REQUIRE(line.IsValid());
    REQUIRE(fixture.Frames());
    const ObjectHandle screen = scope.display->DisplayedWidget();
    REQUIRE(!screen.IsNull());
    CHECK(scope.Draws("Halt!"));
    CHECK(scope.Draws(nullptr, "captionText", "captionBorder"));
    CHECK(scope.Draws(nullptr, "descriptionText", "descriptionBorder"));

    REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
    REQUIRE(scope.Show("A door opens.", SubtitleType::AudioDescription).IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("Halt!"));
    CHECK(scope.Draws("[Wind]", "captionText", "captionBorder"));
    CHECK(scope.Draws("A door opens.", "descriptionText", "descriptionBorder"));

    scope.subtitles->Hide(line);
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws(nullptr));
    CHECK(scope.Draws("[Wind]", "captionText", "captionBorder"));
    scope.subtitles->HideAll();
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws(nullptr, "captionText", "captionBorder"));
    CHECK(scope.Draws(nullptr, "descriptionText", "descriptionBorder"));
    CHECK(scope.display->DisplayedWidget() == screen);
    CHECK(fixture.Viewports().WidgetCount() == 1);
}

// 더 높은 우선순위가 글자를 바꾸고, 그것이 지면 앞의 자막이 돌아오지 않는다(목록에서 밀려났다).
TEST(SubtitleUi_PriorityReplacesText) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Low", SubtitleType::Subtitle, 1.0f).IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("Low"));
    REQUIRE(scope.Show("High", SubtitleType::Subtitle, 9.0f).IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("High"));
    const ActiveSubtitle* visible = scope.subtitles->Visible(SubtitleType::Subtitle);
    REQUIRE(visible != nullptr);
    scope.subtitles->Hide(visible->handle);
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws(nullptr));
}

// 짧은 자막 다음의 긴 자막은 짧은 자막의 너비에 갇히지 않고 한 줄로 보인다. 화면이 좁으면 화면
// 너비에서 줄을 나누고, 다시 넓어지면 한 줄로 돌아온다(창 크기만 바뀌어도 맞춘다).
TEST(SubtitleUi_LongLineAfterShortLine) {
    constexpr const char* Long = "Guard: Halt! Nobody passes.";
    // FixedShaper의 글자 너비 7에 글자 수를 곱한 값이다.
    constexpr float LongWidth = 7.0f * 27.0f;
    // 화면 너비 240에서 좌우 여백(화면 48씩, 배경 16씩)을 뺀 값이다.
    constexpr float NarrowText = 240.0f - 128.0f;
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Hi", SubtitleType::Subtitle, 1.0f).IsValid());
    REQUIRE(fixture.Frames());
    const Vec2 brief = scope.DialogueSize();
    CHECK(brief.x > 0.0f && brief.x < LongWidth);

    REQUIRE(scope.Show(Long, SubtitleType::Subtitle, 9.0f).IsValid());
    REQUIRE(fixture.Frames());
    const Vec2 wide = scope.DialogueSize();
    CHECK(wide.x == LongWidth);
    CHECK(wide.y == brief.y);

    // 배율 2인 480 픽셀은 UI 좌표 240이다.
    REQUIRE(fixture.viewport.Resize(480, ViewportHeight, 2.0f));
    REQUIRE(fixture.Frames());
    const Vec2 narrow = scope.DialogueSize();
    CHECK(narrow.x > 0.0f && narrow.x <= NarrowText);
    CHECK(narrow.y > brief.y);

    REQUIRE(fixture.viewport.Resize(ViewportWidth, ViewportHeight, 1.0f));
    REQUIRE(fixture.Frames());
    CHECK(scope.DialogueSize() == wide);
}

// 자막 화면은 화면 전체를 덮어도 포인터를 받지 않는다.
TEST(SubtitleUi_WidgetIgnoresPointer) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope access(objects.OwnerAccess());
    auto screen =
        objects.Resolve<SubtitleWidget>(objects.OwnerAccess(), scope.display->DisplayedWidget());
    REQUIRE(screen);
    CHECK(screen.Value().Get().Value()->GetVisibility() == ui::Visibility::HitTestInvisible);
    CHECK(screen.Value().Get().Value()->IsLineShown(SubtitleType::Subtitle));
    CHECK(!screen.Value().Get().Value()->IsLineShown(SubtitleType::ClosedCaption));
}

// World를 멈춘 동안에도 audio.subtitles.enabled를 끄면 바로 사라진다.
TEST(SubtitleUi_DisabledWhilePaused) {
    DisplaySettings settings("{}");
    REQUIRE(settings.ready);
    DisplayEngine fixture(&settings.config.Context());
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("Halt!"));
    scope.world->SetPaused(true);
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("Halt!"));
    REQUIRE(settings.config.Context().AddAssignment(config::ConfigLayer::Session, "test",
                                                    "audio.subtitles.enabled", "0"));
    REQUIRE(fixture.Frames(3));
    CHECK(scope.Draws(nullptr));
}

// World마다 자기 자막을 그리고, 끝난 World의 화면만 떨어진다.
TEST(SubtitleUi_WorldsAreIndependent) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld first(fixture, "First");
    DisplayWorld second(fixture, "Second");
    REQUIRE(first.Ready() && second.Ready());
    REQUIRE(first.Show("One").IsValid());
    REQUIRE(second.Show("Two").IsValid());
    REQUIRE(fixture.Frames());
    CHECK(first.Draws("One"));
    CHECK(second.Draws("Two"));
    CHECK(fixture.Viewports().WidgetCount() == 2);
    REQUIRE(fixture.engine->DestroyWorld(first.world));
    REQUIRE(fixture.Frames());
    CHECK(second.Draws("Two"));
    CHECK(fixture.Viewports().WidgetCount() == 1);
}

// 창을 떼면 그리지 않고, 다시 붙이면 그때의 자막을 새로 붙인다.
TEST(SubtitleUi_ViewportReattach) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Before").IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.Draws("Before"));
    fixture.Viewports().Detach();
    CHECK(scope.display->DisplayedWidget().IsNull());
    REQUIRE(scope.Show("After", SubtitleType::Subtitle, 9.0f).IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.display->DisplayedWidget().IsNull());
    REQUIRE(fixture.Viewports().Attach(fixture.viewport));
    REQUIRE(fixture.Frames());
    REQUIRE(!scope.display->DisplayedWidget().IsNull());
    CHECK(scope.Draws("After"));
}

// 글꼴 서비스가 없으면 그리지 않고, 생기면 떠 있던 자막을 그린다.
TEST(SubtitleUi_WaitsForTextShaper) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start(false));
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.display->DisplayedWidget().IsNull());
    REQUIRE(fixture.GiveShaper());
    REQUIRE(fixture.Frames());
    REQUIRE(!scope.display->DisplayedWidget().IsNull());
    CHECK(scope.Draws("Halt!"));
}

// 실행 중 교체는 떠 있는 자막을 옮긴다. 빈 handle은 앞 화면으로 돌아가고, 잘못된 Widget은 쓰던
// 화면을 그대로 둔다.
TEST(SubtitleUi_SetWidgetMovesLines) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    const ObjectHandle original = scope.display->DisplayedWidget();
    REQUIRE(!original.IsNull());

    auto replacement = MakeWidget(fixture);
    REQUIRE(replacement);
    const ObjectHandle other = replacement.Value().Handle();
    REQUIRE(scope.display->SetWidget(other));
    CHECK(scope.UsesWidget(other));
    CHECK(scope.Draws("Halt!"));
    CHECK(fixture.Viewports().WidgetCount() == 1);
    REQUIRE(scope.display->SetWidget(other));
    CHECK(scope.UsesWidget(other));

    ObjectRegistry& objects = fixture.engine->Objects();
    {
        ObjectAccessScope access(objects.OwnerAccess());
        auto plain = objects.NewObject<ui::UserWidget>(objects.OwnerAccess(),
                                                       GeneratedType<ui::UserWidget>::Id());
        REQUIRE(plain);
        CHECK(scope.display->SetWidget(plain.Value().Handle()).Error() == ErrorCode::TypeMismatch);
    }

    CHECK(scope.UsesWidget(other));
    CHECK(scope.Draws("Halt!"));
    REQUIRE(scope.display->SetWidget({}));
    CHECK(scope.UsesWidget(original));
    CHECK(scope.Draws("Halt!"));

    // 다른 World가 쓰는 화면은 가져오지 못한다.
    DisplayWorld second(fixture, "Second");
    REQUIRE(second.Ready());
    CHECK(second.display->SetWidget(original).Error() == ErrorCode::AlreadyExists);
    CHECK(scope.UsesWidget(original));
}

// 지금 쓰는 화면을 다시 주면 아무것도 바뀌지 않는다. 바꾼 뒤 기본 화면의 handle을 주면 빈
// handle과 같게 그 화면으로 돌아간다.
TEST(SubtitleUi_SetWidgetToCurrent) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    const ObjectHandle original = scope.display->DisplayedWidget();
    REQUIRE(!original.IsNull());
    CHECK(scope.display->SetWidget(original));
    CHECK(scope.UsesWidget(original));
    CHECK(scope.display->SetWidget({}));
    CHECK(scope.UsesWidget(original));

    auto other = MakeWidget(fixture);
    REQUIRE(other);
    REQUIRE(scope.display->SetWidget(other.Value().Handle()));
    CHECK(scope.UsesWidget(other.Value().Handle()));
    REQUIRE(scope.display->SetWidget(original));
    CHECK(scope.UsesWidget(original));
    CHECK(scope.Draws("Halt!"));
    CHECK(fixture.Viewports().WidgetCount() == 1);
}

// 창이 떨어진 동안에도 화면을 바꿀 수 있고, 다시 붙은 창에는 그 화면을 쓴다. 붙지 않았어도 다른
// World가 쥔 화면은 가져오지 못하고, 놓으면 쓸 수 있다.
TEST(SubtitleUi_SetWidgetWhileDetached) {
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld first(fixture, "First");
    DisplayWorld second(fixture, "Second");
    REQUIRE(first.Ready() && second.Ready());
    REQUIRE(first.Show("One").IsValid());
    REQUIRE(second.Show("Two").IsValid());
    REQUIRE(fixture.Frames());
    fixture.Viewports().Detach();

    auto made = MakeWidget(fixture);
    REQUIRE(made);
    const ObjectHandle shared = made.Value().Handle();
    REQUIRE(first.display->SetWidget(shared));
    CHECK(first.display->DisplayedWidget().IsNull());
    CHECK(second.display->SetWidget(shared).Error() == ErrorCode::AlreadyExists);
    REQUIRE(fixture.Viewports().Attach(fixture.viewport));
    REQUIRE(fixture.Frames());
    CHECK(first.UsesWidget(shared));
    CHECK(first.Draws("One"));
    CHECK(!second.UsesWidget(shared));
    CHECK(second.Draws("Two"));

    REQUIRE(first.display->SetWidget({}));
    REQUIRE(second.display->SetWidget(shared));
    CHECK(second.UsesWidget(shared));
    CHECK(second.Draws("Two"));
    CHECK(first.Draws("One"));

    // 끝난 World가 쥐었던 화면도 풀린다.
    REQUIRE(fixture.engine->DestroyWorld(second.world));
    REQUIRE(first.display->SetWidget(shared));
    CHECK(first.UsesWidget(shared));
}

// 그리지 못하는 화면은 오류를 한 번만 남기고, 자막 목록이 바뀔 때만 다시 해 본다. 되돌리면 앞
// 화면이 다시 그린다.
TEST(SubtitleUi_FailingWidgetRetriesOnChange) {
    SubtitleErrorCounter errors;
    SystemAllocator logAllocator;
    LogSystem logs(logAllocator, ManualLogs());
    REQUIRE(logs.AddSink(errors));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    DisplayEngine fixture;
    REQUIRE(fixture.Start());
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());

    auto broken = MakeWidget<RefusingSubtitles>(fixture);
    REQUIRE(broken);
    RefusingSubtitles::attempts = 0;
    CHECK(scope.display->SetWidget(broken.Value().Handle()).Error() == ErrorCode::Unsupported);
    CHECK(RefusingSubtitles::attempts == 1);
    REQUIRE(fixture.Frames(8));
    CHECK(RefusingSubtitles::attempts == 1);
    CHECK(scope.display->DisplayedWidget().IsNull());
    REQUIRE(scope.Show("Again", SubtitleType::Subtitle, 9.0f).IsValid());
    REQUIRE(fixture.Frames(8));
    CHECK(RefusingSubtitles::attempts == 2);
    (void)logs.Pump();
    CHECK(errors.count == 1);

    REQUIRE(scope.display->SetWidget({}));
    CHECK(scope.Draws("Again"));
}

// 설정의 Widget은 막지 않고 읽는다: 준비 전에는 보이지 않고, 준비되면 그때의 자막을 그 화면에
// 보인다. 에셋에 없는 칸의 종류는 보이지 않는다.
TEST(SubtitleUi_ConfiguredWidgetLoads) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
            generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
    REQUIRE(AddWidgetAsset(scene, CustomWidgetLow, "dialogueText",
                           ClassRef<ui::UserWidget>::Of<SubtitleWidget>()) &&
            scene.Start());
    DisplaySettings settings(R"({ "SubtitleUi": { "widget": "/Game/P40" } })");
    REQUIRE(settings.ready);
    {
        DisplayEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        DisplayWorld scope(fixture);
        REQUIRE(scope.Ready());
        REQUIRE(scope.Show("Halt!").IsValid());
        REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
        REQUIRE(fixture.Frames());
        CHECK(scope.display->DisplayedWidget().IsNull());
        REQUIRE(fixture.PumpAssets());
        REQUIRE(fixture.Frames());
        REQUIRE(!scope.display->DisplayedWidget().IsNull());
        CHECK(scope.Draws("Halt!"));
        ObjectRegistry& objects = fixture.engine->Objects();
        ObjectAccessScope access(objects.OwnerAccess());
        auto screen = objects.Resolve<SubtitleWidget>(objects.OwnerAccess(),
                                                      scope.display->DisplayedWidget());
        REQUIRE(screen);
        CHECK(screen.Value().Get().Value()->IsLineShown(SubtitleType::Subtitle));
        CHECK(!screen.Value().Get().Value()->IsLineShown(SubtitleType::ClosedCaption));
    }
}

// 스타일 시트를 쓰는 설정 Widget도 World Tick 안에서 뜬다(UiToolkit 53.9.8절). 시트를 읽지 못하면
// 기본 화면이다.
TEST(SubtitleUi_ConfiguredWidgetWithStyleSheet) {
    constexpr bool SheetCases[] = {true, false};
    for (const bool withSheet : SheetCases) {
        asset_test::AssetEnv env;
        input_asset_test::InputAssetScene scene(env);
        REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
                generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
        if (withSheet) {
            REQUIRE(!scene.AddAsset<ui::RichTextStyleSheet>(StyleSheetLow).IsNull());
        }

        REQUIRE(AddStyledWidgetAsset(scene, StyledWidgetLow, StyleSheetLow) && scene.Start());
        DisplaySettings settings(R"({ "SubtitleUi": { "widget": "/Game/P39" } })");
        REQUIRE(settings.ready);
        DisplayEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        DisplayWorld scope(fixture);
        REQUIRE(scope.Ready());
        REQUIRE(scope.Show("Halt!").IsValid());
        REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
        // 화면을 읽은 프레임에 시트를 요청하므로 로더를 두 번 돌린다.
        REQUIRE(fixture.PumpAssets());
        REQUIRE(fixture.Frames());
        REQUIRE(fixture.PumpAssets());
        REQUIRE(fixture.Frames());
        REQUIRE(!scope.display->DisplayedWidget().IsNull());
        CHECK(scope.Draws("Halt!"));
        ObjectRegistry& objects = fixture.engine->Objects();
        ObjectAccessScope access(objects.OwnerAccess());
        auto screen = objects.Resolve<SubtitleWidget>(objects.OwnerAccess(),
                                                      scope.display->DisplayedWidget());
        REQUIRE(screen);
        // 기본 화면에만 자막 방송 칸이 있다.
        CHECK(screen.Value().Get().Value()->IsLineShown(SubtitleType::ClosedCaption) != withSheet);
    }
}

// 매니페스트에 없는 경로와 컨트롤러가 SubtitleWidget이 아닌 에셋은 Error 뒤 기본 화면을 쓴다.
TEST(SubtitleUi_ConfiguredWidgetFallsBack) {
    const StringView paths[] = {R"({ "SubtitleUi": { "widget": "/Game/Missing" } })",
                                R"({ "SubtitleUi": { "widget": "/Game/P41" } })"};
    for (const StringView path : paths) {
        asset_test::AssetEnv env;
        input_asset_test::InputAssetScene scene(env);
        REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
                generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
        REQUIRE(AddWidgetAsset(scene, PlainWidgetLow, "dialogueText",
                               ClassRef<ui::UserWidget>::Of<ui::UserWidget>()) &&
                scene.Start());
        DisplaySettings settings(path);
        REQUIRE(settings.ready);
        DisplayEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        DisplayWorld scope(fixture);
        REQUIRE(scope.Ready());
        REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
        REQUIRE(fixture.PumpAssets());
        REQUIRE(fixture.Frames());
        REQUIRE(!scope.display->DisplayedWidget().IsNull());
        CHECK(scope.Draws("[Wind]", "captionText", "captionBorder"));
    }
}

// 읽었지만 붙이지 못하는 설정 Widget도 Error 한 번 뒤 기본 화면을 쓴다.
TEST(SubtitleUi_ConfiguredWidgetFailsToAttach) {
    SubtitleErrorCounter errors;
    SystemAllocator logAllocator;
    LogSystem logs(logAllocator, ManualLogs());
    REQUIRE(logs.AddSink(errors));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    asset_test::AssetEnv env;
    // 등록은 모듈 타입에 기대므로 모듈보다 먼저 지운다(scene이 먼저 끝난다).
    struct NativeScope {
        explicit NativeScope(TypeRegistry& types) noexcept : types(types) {
        }

        ~NativeScope() {
            if (held) {
                CHECK(types.Unregister(token));
            }
        }

        TypeRegistry& types;
        TypeRegistrationToken token{};
        bool held = false;
    } native(env.types);
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
            generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
    auto registered = RegisterNativeClass<RefusingSubtitles>(env.types);
    REQUIRE(registered);
    native.token = registered.Value();
    native.held = true;
    REQUIRE(AddWidgetAsset(scene, RefusingWidgetLow, "dialogueText",
                           ClassRef<ui::UserWidget>(ObjectTypeIdOf<RefusingSubtitles>())) &&
            scene.Start());
    DisplaySettings settings(R"({ "SubtitleUi": { "widget": "/Game/P42" } })");
    REQUIRE(settings.ready);
    DisplayEngine fixture(&settings.config.Context());
    REQUIRE(fixture.Start());
    fixture.UseAssets(*scene.manager);
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    RefusingSubtitles::attempts = 0;
    REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
    REQUIRE(fixture.PumpAssets());
    REQUIRE(fixture.Frames(4));
    CHECK(RefusingSubtitles::attempts == 1);
    CHECK(scope.Draws("[Wind]", "captionText", "captionBorder"));
    CHECK(!scope.display->DisplayedWidget().IsNull());
    (void)logs.Pump();
    CHECK(errors.count == 1);
}

// 설정 Widget을 읽는 동안 준 화면은 바로 쓴다. 늦게 온 에셋은 읽고 바로 놓으며, 되돌리면 그
// Widget이 뜬다.
TEST(SubtitleUi_SetWidgetWhileLoading) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
            generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
    REQUIRE(AddWidgetAsset(scene, CustomWidgetLow, "dialogueText",
                           ClassRef<ui::UserWidget>::Of<SubtitleWidget>()) &&
            scene.Start());
    DisplaySettings settings(R"({ "SubtitleUi": { "widget": "/Game/P40" } })");
    REQUIRE(settings.ready);
    DisplayEngine fixture(&settings.config.Context());
    REQUIRE(fixture.Start());
    fixture.UseAssets(*scene.manager);
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    CHECK(scope.display->DisplayedWidget().IsNull());

    auto made = MakeWidget(fixture);
    REQUIRE(made);
    const ObjectHandle quick = made.Value().Handle();
    REQUIRE(scope.display->SetWidget(quick));
    CHECK(scope.UsesWidget(quick));
    CHECK(scope.Draws("Halt!"));
    REQUIRE(fixture.PumpAssets());
    REQUIRE(fixture.Frames());
    CHECK(scope.UsesWidget(quick));
    CHECK(scene.LeasesAfterPump(CustomWidgetLow) == 0);

    REQUIRE(scope.display->SetWidget({}));
    const ObjectHandle configured = scope.display->DisplayedWidget();
    CHECK(!configured.IsNull() && configured != quick);
    CHECK(scope.Draws("Halt!"));
    // 설정 에셋에는 자막 방송 칸이 없다(기본 화면이 아니다).
    REQUIRE(scope.Show("[Wind]", SubtitleType::ClosedCaption).IsValid());
    REQUIRE(fixture.Frames());
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope access(objects.OwnerAccess());
    auto screen = objects.Resolve<SubtitleWidget>(objects.OwnerAccess(), configured);
    REQUIRE(screen);
    CHECK(!screen.Value().Get().Value()->IsLineShown(SubtitleType::ClosedCaption));
}

// 준비를 기다리는 World가 먼저 끝나도 늦은 결과를 안전하게 버린다.
TEST(SubtitleUi_WorldEndsWhileLoading) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk() &&
            generated::SubtitleUi::RegisterModuleTypes(env.modules).IsOk());
    REQUIRE(AddWidgetAsset(scene, CustomWidgetLow, "dialogueText",
                           ClassRef<ui::UserWidget>::Of<SubtitleWidget>()) &&
            scene.Start());
    DisplaySettings settings(R"({ "SubtitleUi": { "widget": "/Game/P40" } })");
    REQUIRE(settings.ready);
    DisplayEngine fixture(&settings.config.Context());
    REQUIRE(fixture.Start());
    fixture.UseAssets(*scene.manager);
    DisplayWorld scope(fixture);
    REQUIRE(scope.Ready());
    REQUIRE(scope.Show("Halt!").IsValid());
    REQUIRE(fixture.Frames());
    REQUIRE(fixture.engine->DestroyWorld(scope.world));
    REQUIRE(fixture.PumpAssets());
    REQUIRE(fixture.Frames());
    CHECK(fixture.Viewports().WidgetCount() == 0);
    CHECK(scene.LeasesAfterPump(CustomWidgetLow) == 0);
}

// viewport Subsystem이 없는 구성(서버)에서는 표시만 하지 않고 자막 목록은 그대로다.
TEST(SubtitleUi_WithoutViewportSubsystem) {
    SystemAllocator allocator;
    Engine engine(allocator);
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    REQUIRE(engine.Initialize(config));
    const WorldSubsystemType types[] = {SubtitleWorldSubsystem::Type(),
                                        SubtitleDisplaySubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "SubtitleNoViewportTest";
    desc.subsystems = Span<const WorldSubsystemType>(types, 2);
    desc.kind = WorldKind::Game;
    desc.beginPlay = true;
    auto world = engine.CreateWorld(desc);
    REQUIRE(world);
    auto* subtitles = world.Value()->GetSubsystem<SubtitleWorldSubsystem>();
    auto* display = world.Value()->GetSubsystem<SubtitleDisplaySubsystem>();
    REQUIRE(subtitles != nullptr && display != nullptr);
    SubtitleValue value;
    value.text = Text::FromValue("Halt!");
    REQUIRE(subtitles->Show(Move(value)));
    REQUIRE(engine.RunFrame());
    CHECK(subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    CHECK(display->DisplayedWidget().IsNull());
    CHECK(display->SetWidget({}).Error() == ErrorCode::NotReady);
    REQUIRE(engine.Shutdown());
}

} // namespace rocks::subtitle_ui_test
