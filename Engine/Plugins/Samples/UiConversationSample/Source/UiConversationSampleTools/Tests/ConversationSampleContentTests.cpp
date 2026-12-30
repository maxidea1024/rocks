#include "../../../../../../Source/Developer/AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../../../../../../Source/Runtime/UiWidget/Tests/RichTextWidgetTestSupport.h"
#include "../../../../../../Source/Runtime/UiWidget/Tests/WarningCapture.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Input/InputTypes.h>
#include <InputActions/InputKey.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <UiAssetTools/EditorPackageWidgetAssetSource.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiConversationSample/ChatLineViewModel.generated.h>
#include <UiConversationSample/ChatScreen.generated.h>
#include <UiConversationSample/ConversationKeyDecorator.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSample/DialogueScreen.generated.h>
#include <UiConversationSampleTools/ConversationSampleAssets.h>
#include <UiConversationSampleTools/ConversationSampleContentCommandlet.h>
#include <UiCore/NavigationConfig.h>
#include <UiCore/TextInputContext.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

// ui-conversation-content 명령과, 그 에셋으로 만든 대화·채팅 화면의
// 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.6절 UH4d).
using namespace rocks;
namespace conversation_sample_content_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::conversation_sample;

namespace {

constexpr StringView ConversationProjectDescriptor =
    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": "
    "\"UiConversationSample\", \"enabled\": true } ] }\n";
constexpr Vec2 ScreenArea{1280, 720};
constexpr ContextId ConversationGameContext{0x434f4e5647414d45ull, 1};
// 화면을 쓰는 UI 사용자다.
constexpr uint32 ScreenUser = 0;

struct ConversationRun {
    explicit ConversationRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        // UiWorld의 의존 폐포가 Widget·화면·입력 타입을 모두 든다. 견본 타입은 프로젝트가 켠
        // 플러그인에서 온다.
        context.typeModule = "UiWorld";
    }

    template <class Command>
    int32 Call(Command* command, Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    StringView Out() const noexcept {
        return captured.out.View();
    }
    StringView Error() const noexcept {
        return captured.error.View();
    }

    AssetCommandContext context;
    Captured captured;
};

// `--project=<장면>` 인자다.
struct ProjectOption {
    explicit ProjectOption(const CommandScene& scene) noexcept : builder(Span<char>(text)) {
        ready = static_cast<bool>(builder.TryAppendFormat("--project={}", scene.root.Root()));
    }

    char text[512] = {};
    FixedStringBuilder builder;
    bool ready = false;
};

// 활성 입력 문맥만 기억하는 IME 대역이다. 끌 때 조합을 확정한다(플랫폼과 같다).
class ConversationTextInput final : public ui::TextInputService {
public:
    void Activate(ui::TextInputContext& context) noexcept override {
        active = &context;
    }
    void Deactivate(ui::TextInputContext& context) noexcept override {
        if (active == &context && context.IsComposing()) {
            context.EndComposition();
        }

        active = nullptr;
    }
    void CancelComposition(ui::TextInputContext&) noexcept override {
    }
    void NotifyLayoutChanged(ui::TextInputContext&) noexcept override {
    }
    void Process(uint32) noexcept override {
    }

    ui::TextInputContext* active = nullptr;
};

// 견본 에셋을 쓴 프로젝트와, 화면 하나를 올린 앱이다.
struct ScreenBench {
    explicit ScreenBench(const char* name) noexcept : scene(name), run(allocator) {
    }

    ~ScreenBench() {
        // 컨테이너가 부서지며 미룬 통지를 넣으므로 앱보다 먼저 그 통지를 돌린다(21.4절).
        if (app && objects) {
            ObjectAccessScope scope(objects->OwnerAccess());
            app->SetRoot({});
            stack = {};
            app->Shutdown();
            screen.Reset();
        }
    }

    // 에셋을 쓰고 asset 화면을 만든다. 아직 올리지 않는다.
    bool Open(AssetId asset) noexcept {
        const ProjectOption project(scene);
        if (!scene.ready || !project.ready ||
            !scene.WriteFile("Scene.rocksproject", ConversationProjectDescriptor)) {
            return false;
        }

        const StringView write[] = {project.builder.View()};
        if (run.Call(&RunConversationContentCommand, write) != 0) {
            return false;
        }

        session = MakeUnique<EditSession>(run.context);
        Result<int32> failure = Result<int32>::Success(1);
        CommandletOutput output = run.captured.Output();
        if (!session || !OpenSession(output, allocator, "conversation-content-test",
                                     scene.root.Root(), {}, {}, false, *session, failure)) {
            return false;
        }

        ui_asset_tools::EditorPackageWidgetAssetSource source(session->service->Packages());
        ui::WidgetTemplateLibrary library(source, allocator);
        ui::WidgetCompileDiagnostic why(allocator);
        auto compiled = library.FindOrCompile(asset, &why);
        objects = MakeUnique<ObjectRegistry>(
            allocator, session->service->Packages().Registry().Types(), ConversationGameContext);
        app = MakeUnique<ui::Application>(allocator);
        if (!compiled || !objects || !app) {
            return false;
        }

        ObjectAccessScope scope(objects->OwnerAccess());
        auto made = compiled.Value()->Instantiate(*objects, {}, "Screen");
        auto shaper = SharedPtr<ui::test::RunShaper>::TryMake(allocator, allocator);
        auto service = SharedPtr<ConversationTextInput>::TryMake(allocator);
        auto container = SharedPtr<ui::ScreenStack>::TryMake(allocator, *objects, ScreenUser);
        if (!made || !shaper || !service || !container ||
            !app->SetTextInputService(service.Value())) {
            return false;
        }

        screen = Move(made.Value());
        textInput = service.Value();
        stack = container.Value();
        auto widget =
            objects->ResolveForWrite<ui::UserWidget>(objects->OwnerAccess(), screen.Handle());
        auto tree = widget ? objects->ResolveForWrite<ui::WidgetTree>(
                                 objects->OwnerAccess(), widget.Value().Get().Value()->Tree())
                           : Result<Borrow<ui::WidgetTree>>::Failure(widget.Error());
        if (!tree) {
            return false;
        }

        tree.Value().Get().Value()->SetTextShaper(shaper.Value());
        app->SetRoot(stack);
        // 시험은 화면을 올리기 전에 대화와 기록을 채운다.
        return static_cast<bool>(widget.Value().Get().Value()->Initialize(*objects));
    }

    // 화면을 올리고 배치한다.
    bool Push() noexcept {
        return stack->AddScreen(screen.Handle()) && Frame() && Frame();
    }

    // 한 프레임을 seconds만큼 흘리고 배치한다.
    bool Frame(double seconds = 0) noexcept {
        time += seconds;
        app->BeginFrame(ui::FrameTime{time, seconds});
        return static_cast<bool>(app->UpdatePaintCache(ui::Geometry::Root(ScreenArea, {}), 1.0f));
    }

    // 화면 트리에서 이름이 name인 Widget이다(없으면 빈 handle).
    ObjectHandle Named(StringView name) noexcept {
        return NamedIn(screen.Handle(), name);
    }

    ObjectHandle NamedIn(ObjectHandle owner, StringView name) noexcept {
        auto widget = objects->Resolve<ui::UserWidget>(objects->OwnerAccess(), owner);
        auto tree = widget ? objects->Resolve<ui::WidgetTree>(objects->OwnerAccess(),
                                                              widget.Value().Get().Value()->Tree())
                           : Result<Borrow<ui::WidgetTree>>::Failure(widget.Error());
        if (!tree) {
            return {};
        }

        auto found = tree.Value().Get().Value()->FindWidget(*objects, name);
        return found ? found.Value() : ObjectHandle{};
    }

    template <class T>
    Result<Borrow<T>> Write(ObjectHandle handle) noexcept {
        return objects->ResolveForWrite<T>(objects->OwnerAccess(), handle);
    }

    // name Widget의 Element가 초점을 가졌는지다(안쪽 포함).
    bool HasFocus(StringView name) noexcept {
        auto widget = objects->Resolve<ui::Widget>(objects->OwnerAccess(), Named(name));
        const SharedPtr<ui::Element> focus = app->GetFocus(ScreenUser);
        const SharedPtr<ui::Element> element =
            widget ? widget.Value().Get().Value()->CachedElement() : SharedPtr<ui::Element>{};
        return focus && element && focus->IsWithin(*element);
    }

    template <class T, class... Args>
    UniquePtr<T> MakeUnique(Args&&... args) noexcept {
        auto made = UniquePtr<T>::TryMake(allocator, Forward<Args>(args)...);
        return made ? Move(made.Value()) : UniquePtr<T>{};
    }

    SystemAllocator allocator;
    CommandScene scene;
    ConversationRun run;
    UniquePtr<EditSession> session;
    UniquePtr<ObjectRegistry> objects;
    UniquePtr<ui::Application> app;
    SharedPtr<ConversationTextInput> textInput;
    SharedPtr<ui::ScreenStack> stack;
    RootRef<ui::UserWidget> screen;
    double time = 0;
};

// 견본 대본을 게임 Registry에 새로 만든다(에셋 Registry의 것과 같은 내용).
RootRef<ConversationScript> MakeScript(ScreenBench& bench) noexcept {
    const ObjectAccessContext access = bench.objects->OwnerAccess();
    auto made = bench.objects->NewObject<ConversationScript>(
        access, GeneratedType<ConversationScript>::Id());
    if (!made || !BuildConversationScript(*bench.objects, made.Value().Handle())) {
        return {};
    }

    return Move(made.Value());
}

} // namespace

TEST(UiConversationContent_WritesValidAssets) {
    SystemAllocator allocator;
    CommandScene scene("ui-conversation-content-write");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Scene.rocksproject", ConversationProjectDescriptor));
    const ProjectOption project(scene);
    REQUIRE(project.ready);
    ConversationRun run(allocator);

    const StringView write[] = {project.builder.View()};
    CHECK(run.Call(&RunConversationContentCommand, write) == 0);
    CHECK(run.Error() == StringView());
    char expected[1024] = {};
    FixedStringBuilder lines{Span<char>(expected)};
    REQUIRE(lines.TryAppendFormat("{} {}\n{} {}\n{} {}\n{} {}\n", ConversationContinueActionPath,
                                  AssetId{ConversationContinueActionId},
                                  ConversationInputContextPath, AssetId{ConversationInputContextId},
                                  ConversationStylesPath, ConversationStylesId,
                                  ConversationScriptPath, ConversationScriptId));
    REQUIRE(lines.TryAppendFormat("{} {}\n{} {}\n{} {}\n{} {}\n", ConversationChoicePath,
                                  ConversationChoiceId, ConversationScreenPath,
                                  ConversationScreenId, ChatLinePath, ChatLineId, ChatScreenPath,
                                  ChatScreenId));
    CHECK(run.Out() == lines.View());

    // 네 위젯 에셋이 Compile 규칙(결합 필드·엔트리·시트·데코레이터 클래스)을 모두 지킨다.
    const StringView validate[] = {"--ui", project.builder.View()};
    CHECK(run.Call(&RunUiValidateCommand, validate) == 0);
    CHECK(run.Error() == StringView());
    CHECK(run.Out().StartsWith("validate: 4 widget assets", StringComparison::CaseSensitive));

    // 이미 있으면 쓰지 않고, --replace면 같은 id로 다시 쓴다.
    CHECK(run.Call(&RunConversationContentCommand, write) == 1);
    CHECK(run.Error().Contains("ui-conversation-content: DuplicatePath"));
    const StringView replace[] = {project.builder.View(), "--replace"};
    CHECK(run.Call(&RunConversationContentCommand, replace) == 0);
    CHECK(run.Out() == lines.View());
    CHECK(run.Call(&RunUiValidateCommand, validate) == 0);
}

TEST(UiConversationContent_NeedsEnabledPlugin) {
    SystemAllocator allocator;
    CommandScene scene("ui-conversation-content-disabled");
    REQUIRE(scene.ready);
    const ProjectOption project(scene);
    REQUIRE(project.ready);
    ConversationRun run(allocator);
    const StringView write[] = {project.builder.View()};
    CHECK(run.Call(&RunConversationContentCommand, write) == 1);
    CHECK(run.Out() == StringView());
    CHECK(run.Error().StartsWith("ui-conversation-content: NotEnabled: ",
                                 StringComparison::CaseSensitive));
    CHECK(run.Error().Contains("does not enable the UiConversationSample plugin"));
    CHECK(!scene.Exists("Content/Ui/W_Conversation.rasset"));
    CHECK(!scene.Exists("Content/Input/IA_ConversationContinue.rasset"));

    const StringView unknown[] = {"extra"};
    CHECK(run.Call(&RunConversationContentCommand, unknown) == 2);
    CHECK(
        run.Error().StartsWith("usage: ui-conversation-content", StringComparison::CaseSensitive));
}

// 초점을 가진 선택지 목록이 먹는 navigation key는 계속 key가 될 수 없다.
TEST(UiConversationContent_ContinueKeysAreNotNavigationKeys) {
    const ui::NavigationConfig& navigation = ui::NavigationConfig::Default();
    for (const StringView name : ConversationContinueKeys) {
        const Result<input::InputKey> key = input::ParseInputKey(name);
        REQUIRE(key);
        if (key.Value().kind == input::InputKeyKind::Keyboard) {
            CHECK(!navigation
                       .DirectionFromKey(
                           input::InputEvent::KeyDown(static_cast<input::Key>(key.Value().code)),
                           ui::KeyChord{})
                       .HasValue());
        } else {
            REQUIRE(key.Value().kind == input::InputKeyKind::GamepadButton);
            CHECK(!navigation
                       .DirectionFromGamepad(static_cast<input::GamepadButton>(key.Value().code))
                       .HasValue());
        }
    }
}

// 글자는 시간만큼 드러나고 남은 시간은 다음 프레임으로 넘어간다. 확인은 건너뛰기 → 다음 → 선택
// 순서로 판단하고 끝에서 화면을 닫는다.
TEST(UiConversationContent_DialogueRevealsAndBranches) {
    ScreenBench bench("ui-conversation-dialogue");
    REQUIRE(bench.Open(ConversationScreenId));
    ui::test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    const RootRef<ConversationScript> script = MakeScript(bench);
    REQUIRE(!script.Handle().IsNull());
    auto screen = bench.Write<DialogueScreen>(bench.screen.Handle());
    REQUIRE(screen);
    DialogueScreen& dialogue = *screen.Value().Get().Value();
    CHECK(!dialogue.Continue());
    CHECK(dialogue.SetRevealMilliseconds(-1).Error() == ErrorCode::InvalidArgument);
    REQUIRE(dialogue.SetRevealMilliseconds(10));
    {
        auto lines = bench.Write<ConversationScript>(script.Handle());
        REQUIRE(lines);
        REQUIRE(dialogue.Start(*lines.Value().Get().Value()));
    }

    REQUIRE(bench.Push());
    CHECK(dialogue.CurrentLine() == 0);
    CHECK(dialogue.IsRevealing());
    CHECK(dialogue.InputMapping() == AssetId{ConversationInputContextId});
    auto bodyBorrow = bench.Write<ui::RichTextBlockWidget>(bench.Named(DialogueBodyName));
    auto listBorrow = bench.Write<ui::ListViewWidget>(bench.Named(DialogueChoicesName));
    REQUIRE(bodyBorrow && listBorrow);
    ui::RichTextBlockWidget& body = *bodyBorrow.Value().Get().Value();
    ui::ListViewWidget& list = *listBorrow.Value().Get().Value();
    CHECK(body.RevealedClusters() == Optional<usize>(usize{0}));
    CHECK(!body.FindDecorator(*bench.objects, GeneratedType<ConversationKeyDecorator>::Id())
               .IsNull());

    // 프레임 타이머가 드러낸다: 25 ms에 둘, 이어 5 ms에 하나(남은 5 ms를 더한다).
    REQUIRE(bench.Frame(0.025));
    CHECK(body.RevealedClusters() == Optional<usize>(usize{2}));
    REQUIRE(bench.Frame(0.0051));
    CHECK(body.RevealedClusters() == Optional<usize>(usize{3}));

    // 다른 화면이 덮은 동안에는 멈추고, 돌아오면 이어서 드러난다.
    auto cover = bench.stack->AddScreen(ClassRef<ui::Screen>::Of<ui::Screen>());
    REQUIRE(cover);
    REQUIRE(bench.Frame(0.1));
    CHECK(body.RevealedClusters() == Optional<usize>(usize{3}));
    REQUIRE(bench.stack->Back());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame(0.02));
    REQUIRE(body.RevealedClusters().HasValue());
    CHECK(*body.RevealedClusters() == 5);

    // 건너뛰기는 끝까지 드러내기만 한다. 그다음 확인이 다음 대사다.
    CHECK(dialogue.Continue());
    CHECK(!dialogue.IsRevealing());
    CHECK(!body.RevealedClusters());
    CHECK(dialogue.CurrentLine() == 0);
    CHECK(dialogue.Continue());
    CHECK(dialogue.CurrentLine() == 1);

    // 긴 프레임도 이 대사를 넘지 않는다.
    dialogue.Advance(1000);
    CHECK(!dialogue.IsRevealing());
    CHECK(dialogue.CurrentLine() == 1);
    dialogue.Advance(1000);
    CHECK(dialogue.CurrentLine() == 1);
    CHECK(dialogue.Continue());
    REQUIRE(dialogue.CurrentLine() == ConversationScriptChoiceLine);

    // 선택지는 다 드러난 뒤에 보이고 첫 항목이 골라져 초점을 가진다.
    CHECK(list.GetVisibility() == ui::Visibility::Collapsed);
    CHECK(list.Items().Size() == 2);
    CHECK(dialogue.Continue());
    CHECK(list.GetVisibility() == ui::Visibility::Visible);
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(list.SelectedItem() == list.Items()[0]);
    CHECK(bench.HasFocus(DialogueChoicesName));
    REQUIRE(list.SetSelectedItem(list.Items()[1]));
    CHECK(dialogue.Continue());
    CHECK(dialogue.CurrentLine() == 4);
    CHECK(list.GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.Frame());
    // 선택지가 없는 대사에서는 화면이 초점을 가진다.
    CHECK(!bench.HasFocus(DialogueChoicesName));
    CHECK(dialogue.CachedElement());
    CHECK(bench.app->GetFocus(ScreenUser) == dialogue.CachedElement());

    // 끝에서 확인하면 화면이 닫힌다.
    CHECK(dialogue.Continue());
    CHECK(dialogue.Continue());
    CHECK(dialogue.CurrentLine() == ConversationScriptEnd);
    CHECK(!dialogue.IsActive());
    CHECK(!dialogue.Continue());
    CHECK(warnings.UiWarnings() == 0);
}

// 0 ms는 바로 모두 드러낸다. 잘못된 대본은 진행 중인 대화를 바꾸지 않는다.
TEST(UiConversationContent_DialogueInstantAndBadScript) {
    ScreenBench bench("ui-conversation-dialogue-bad");
    REQUIRE(bench.Open(ConversationScreenId));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    const RootRef<ConversationScript> script = MakeScript(bench);
    REQUIRE(!script.Handle().IsNull());
    auto screen = bench.Write<DialogueScreen>(bench.screen.Handle());
    auto lines = bench.Write<ConversationScript>(script.Handle());
    REQUIRE(screen && lines);
    DialogueScreen& dialogue = *screen.Value().Get().Value();
    ConversationScript& source = *lines.Value().Get().Value();
    REQUIRE(dialogue.SetRevealMilliseconds(0));
    // 프레임을 기다리지 않는다.
    REQUIRE(dialogue.Start(source));
    CHECK(!dialogue.IsRevealing());
    REQUIRE(bench.Push());
    REQUIRE(bench.Frame(0.001));
    CHECK(!dialogue.IsRevealing());
    CHECK(dialogue.CurrentLine() == 0);

    source.lines[0].next = 99;
    CHECK(dialogue.Start(source).Error() == ErrorCode::InvalidArgument);
    CHECK(dialogue.CurrentLine() == 0);
    // 화면이 쥔 사본은 바뀌지 않아 다음 대사로 그대로 간다.
    CHECK(dialogue.Continue());
    CHECK(dialogue.CurrentLine() == 1);
}

// 보내기: 공백만이면 보내지 않고, 앞뒤 공백은 떼고, 보낸 뒤 비우고 입력란으로 초점을 돌린다. 태그
// 같은 글자는 그대로 남는다.
TEST(UiConversationContent_ChatSends) {
    ScreenBench bench("ui-conversation-chat");
    REQUIRE(bench.Open(ChatScreenId));
    ui::test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    REQUIRE(bench.Push());
    auto screen = bench.Write<ChatScreen>(bench.screen.Handle());
    auto inputBorrow = bench.Write<ui::EditableTextWidget>(bench.Named(ChatInputName));
    auto listBorrow = bench.Write<ui::ListViewWidget>(bench.Named(ChatHistoryName));
    REQUIRE(screen && inputBorrow && listBorrow);
    ChatScreen& chat = *screen.Value().Get().Value();
    ui::EditableTextWidget& input = *inputBorrow.Value().Get().Value();
    ui::ListViewWidget& list = *listBorrow.Value().Get().Value();
    CHECK(bench.HasFocus(ChatInputName));

    CHECK(!chat.Send());
    // 전각 공백(U+3000)도 공백이다.
    REQUIRE(input.SetText("  　"));
    CHECK(!chat.Send());
    CHECK(input.GetText() == "  　");
    REQUIRE(input.SetText(" <em>안녕</> 　"));
    const Result<bool> entered =
        bench.app->RouteKey(ScreenUser, input::InputEvent::KeyDown(input::Key::Enter));
    REQUIRE(entered);
    REQUIRE(chat.LineCount() == 1);
    CHECK(input.GetText().IsEmpty());
    CHECK(bench.HasFocus(ChatInputName));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    {
        auto line = bench.objects->Resolve<ChatLineViewModel>(bench.objects->OwnerAccess(),
                                                              list.Items()[0]);
        REQUIRE(line);
        CHECK(line.Value().Get().Value()->Body().IsIdentical(Text::FromValue("<em>안녕</>")));
        auto label = bench.objects->Resolve<ui::TextLabelWidget>(
            bench.objects->OwnerAccess(),
            bench.NamedIn(list.EntryWidgetFromItem(list.Items()[0]), ChatLineBodyName));
        REQUIRE(label);
        CHECK(label.Value().Get().Value()->GetText().IsIdentical(Text::FromValue("<em>안녕</>")));
    }

    // 버튼도 같은 길이고 초점이 입력란으로 돌아온다.
    REQUIRE(input.SetText("again"));
    {
        auto button = bench.Write<ui::ButtonWidget>(bench.Named(ChatSendName));
        REQUIRE(button);
        const SharedPtr<ui::Element> element = button.Value().Get().Value()->CachedElement();
        REQUIRE(element);
        REQUIRE(bench.app->SetFocus(ScreenUser, element));
    }

    // 초점을 잃은 확정은 보내기가 아니다.
    CHECK(chat.LineCount() == 1);
    CHECK(input.GetText() == "again");
    REQUIRE(bench.app->RouteKey(ScreenUser, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(bench.app->RouteKey(ScreenUser, input::InputEvent::KeyUp(input::Key::Enter)));
    CHECK(chat.LineCount() == 2);
    CHECK(bench.HasFocus(ChatInputName));
    CHECK(warnings.UiWarnings() == 0);
}

// 조합 중에는 어느 길로도 보내지 않고 글자도 그대로다. 확정하면 확정된 전체 글자를 보낸다.
TEST(UiConversationContent_ChatWaitsForComposition) {
    ScreenBench bench("ui-conversation-chat-ime");
    REQUIRE(bench.Open(ChatScreenId));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    REQUIRE(bench.Push());
    auto screen = bench.Write<ChatScreen>(bench.screen.Handle());
    auto inputBorrow = bench.Write<ui::EditableTextWidget>(bench.Named(ChatInputName));
    REQUIRE(screen && inputBorrow);
    ChatScreen& chat = *screen.Value().Get().Value();
    ui::EditableTextWidget& input = *inputBorrow.Value().Get().Value();
    REQUIRE(input.SetText("ab"));
    REQUIRE(bench.textInput->active != nullptr);
    ui::TextInputContext& context = *bench.textInput->active;
    const uint32 end = context.GetTextLength();
    const char16_t syllable[] = {0xAC00};
    CHECK(!input.IsComposing());
    context.BeginComposition();
    context.SetText(end, 0, syllable);
    context.UpdateCompositionRange(end, 1);
    context.SetSelection(end + 1, 0);
    CHECK(input.IsComposing());
    CHECK(!chat.Send());
    REQUIRE(bench.app->RouteKey(ScreenUser, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(chat.LineCount() == 0);
    CHECK(input.GetText() == "ab");

    // 초점이 버튼으로 옮겨 가면 확정되고, 그 글자까지 보낸다.
    auto button = bench.Write<ui::ButtonWidget>(bench.Named(ChatSendName));
    REQUIRE(button);
    REQUIRE(bench.app->SetFocus(ScreenUser, button.Value().Get().Value()->CachedElement()));
    CHECK(!input.IsComposing());
    CHECK(input.GetText() == "ab가");
    CHECK(chat.LineCount() == 0);
    CHECK(chat.Send());
    CHECK(chat.LineCount() == 1);
}

// 기록은 최대 줄 수를 지키고, 맨 아래를 보고 있을 때만 새 줄을 따라간다.
TEST(UiConversationContent_ChatHistoryFollowsAndTrims) {
    ScreenBench bench("ui-conversation-chat-history");
    REQUIRE(bench.Open(ChatScreenId));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    auto screen = bench.Write<ChatScreen>(bench.screen.Handle());
    REQUIRE(screen);
    ChatScreen& chat = *screen.Value().Get().Value();
    CHECK(chat.SetMaxLines(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(chat.SetMaxLines(40));
    char text[32];
    const auto add = [&](uint32 index) noexcept {
        FixedStringBuilder builder{Span<char>(text)};
        return builder.TryAppendFormat("Message {}", index) &&
               chat.AddMessage(Text::FromValue("Mira"), builder.View());
    };
    for (uint32 index = 0; index < 50; ++index) {
        REQUIRE(add(index));
    }

    CHECK(chat.LineCount() == 40);
    REQUIRE(bench.Push());
    auto listBorrow = bench.Write<ui::ListViewWidget>(bench.Named(ChatHistoryName));
    REQUIRE(listBorrow);
    ui::ListViewWidget& list = *listBorrow.Value().Get().Value();
    // 화면에 처음 뜰 때 마지막 줄을 보인다.
    CHECK(list.ScrollDistanceRemaining() <= 1);
    CHECK(list.ScrollOffset() > 0);
    CHECK(!list.EntryWidgetFromItem(list.Items()[39]).IsNull());
    REQUIRE(add(50));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(chat.LineCount() == 40);
    CHECK(list.ScrollDistanceRemaining() <= 1);
    CHECK(!list.EntryWidgetFromItem(list.Items()[39]).IsNull());

    // 위를 보고 있으면 따라가지 않는다.
    REQUIRE(chat.SetMaxLines(200));
    REQUIRE(list.ScrollToStart());
    REQUIRE(bench.Frame());
    const ObjectHandle top = list.Items()[0];
    CHECK(list.ScrollDistanceRemaining() > 1);
    REQUIRE(add(51));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(list.ScrollOffset() == 0);
    CHECK(!list.EntryWidgetFromItem(top).IsNull());

    // 줄이면 앞줄부터 버린다.
    REQUIRE(chat.SetMaxLines(3));
    CHECK(chat.LineCount() == 3);
    {
        auto first = bench.objects->Resolve<ChatLineViewModel>(bench.objects->OwnerAccess(),
                                                               list.Items()[0]);
        REQUIRE(first);
        CHECK(first.Value().Get().Value()->Body().IsIdentical(Text::FromValue("Message 49")));
    }
}

} // namespace conversation_sample_content_tests_file
