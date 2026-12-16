#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ShellSparksRetire.h"
#include "../Private/Shell/ShellSparksSave.h"

#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <cstdio>
#include <cstring>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildRequest.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <Localization/TextContext.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/ManualClock.h>
#include <UiCore/ModalWindowService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// Retire ID 흐름 시험이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.127절 d4-D1–d4-D4와 d4 리뷰
// 반영): 은퇴 요청의 오류와 다음 compile, 도구 인자 `--retire-ids`, 결과 알림 넷, 진행 없이 직접
// 알림과 링크, 은퇴 안 됨의 진단 목록 유지, 시작 실패·꺼짐 알림, 확인 대화상자(본문·Cancel·Retire·
// 열린 동안 둘째 요청·띄우지 못함), 행 메뉴 항목(중복·상한·꺼짐·목록이 바뀐 뒤 실행). 도구는 가짜
// process이고 모달 창은 두 번째 Application에 내용을 붙이는 가짜 서비스다.

namespace shell_sparks_retire_tests_file {

using namespace rocks;
using namespace rocks::editor;
using project_build_test::FakeBuildProcess;
using sparks_scan_test::SparksScanProject;

namespace {

constexpr int64 RetireSourceTicks = 638000001500000000;
constexpr int64 RetireNewerTicks = 638000001600000000;
constexpr StringView RetireProjectName = "Cave";
constexpr StringView RetireConfiguration = "Debug";
constexpr StringView RetireTool = "Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe";
constexpr StringView RetireSdkRoot = "Sdk";
// 조용한 시간을 넘는 간격이다(초).
constexpr double RetireLongWait = 0.5;
constexpr StringView RetireFieldEntry = "field:Game/Hero.Health";
constexpr StringView RetireTypeEntry = "type:Game/Old";
constexpr StringView RetireArgumentList = "field:Game/Hero.Health,type:Game/Old";
constexpr StringView RetireOption = "--retire-ids";
constexpr StringView RetireListingId = "Sparks";
// 결과 알림의 제목·링크 글이다.
constexpr StringView RetireNoticeTitle = "Compiling Sparks scripts";
constexpr StringView RetireShowLog = "Show Log";
constexpr StringView RetireShowMessageLog = "Show Message Log";
// 은퇴 compile이 아닌 끝에서 앞 실행이 남긴 진단 수다(FillLostDiagnostics).
constexpr usize RetireLostDiagnosticCount = 2;
// 알림 글자 폭과 시험 창 크기다(셰이핑 결과는 보지 않는다).
constexpr float RetireGlyphAdvance = 8.0f;
constexpr Vec2 RetireArea{800, 600};
// 은퇴 항목 상한을 넘는 수와 한 항목 byte 상한을 넘는 길이다.
constexpr usize RetireTooMany = MaxRetireIdsPerCompile + 1;
constexpr usize RetireTooLongBytes = MaxRetireIdBytes + 1;
// 확인 대화상자 단추 번호다(Retire·Cancel).
constexpr usize RetirePromptRetireIndex = 0;
constexpr usize RetirePromptCancelIndex = 1;

// 구조 출력 줄이다(러너 JSON Lines, 끝 개행 포함).
constexpr StringView RetireLostDiagnostic =
    R"({"kind":"diagnostic","code":"S1005","name":"data-id-lost","path":"C:/P/Pkg/Game.rocksids.json","line":3,"column":5,"endLine":3,"endColumn":20,"message":"stable ID is lost","actions":[{"kind":"retireId","entry":"field:Game/Hero.Health"}]})"
    "\n";
constexpr StringView RetireOldDiagnostic =
    R"({"kind":"diagnostic","code":"S1005","name":"data-id-lost","path":"C:/P/Pkg/Game.rocksids.json","line":9,"column":5,"endLine":9,"endColumn":20,"message":"stable ID is lost","actions":[{"kind":"retireId","entry":"type:Game/Old"}]})"
    "\n";
constexpr StringView RetireTypeDiagnostic =
    R"({"kind":"diagnostic","code":"S0201","path":"C:/P/Pkg/Main.spark","line":1,"column":1,"endLine":1,"endColumn":4,"message":"unknown type"})"
    "\n";
constexpr StringView RetireIdsTwo =
    R"({"kind":"result","command":"ids","diagnostics":0,"modules":1,"exit":0,"issued":0,"renamed":0,"retired":2})"
    "\n";
constexpr StringView RetireIdsOne =
    R"({"kind":"result","command":"ids","diagnostics":0,"modules":1,"exit":0,"issued":0,"renamed":0,"retired":1})"
    "\n";
constexpr StringView RetireBuildClean =
    R"({"kind":"result","command":"build","diagnostics":0,"modules":1,"exit":0,"written":1})"
    "\n";
constexpr StringView RetireBuildFailedOne =
    R"({"kind":"result","command":"build","diagnostics":1,"modules":1,"exit":1,"written":0})"
    "\n";
constexpr StringView RetireBuildFailedTwo =
    R"({"kind":"result","command":"build","diagnostics":2,"modules":1,"exit":1,"written":0})"
    "\n";
constexpr StringView RetireRunnerError =
    R"json({"kind":"log","level":"error","message":"Sparks: retiring the stable IDs failed (exit 1)"})json"
    "\n";

bool RetireProgramRelative(char (&out)[256]) noexcept {
    const int count = snprintf(
        out, sizeof(out), "out/%.*s-caveeditor-debug/Sparks/Program.sparkprogram.json",
        static_cast<int>(SparksHostPlatformName.ByteCount()), SparksHostPlatformName.Data());
    return count > 0 && static_cast<usize>(count) < sizeof(out);
}

// 패키지 하나·원천 하나와 그보다 늦은 목록을 둔 프로젝트다(시작 때 compile하지 않는다).
bool FillRetireProject(const SparksScanProject& project) noexcept {
    char relative[256];
    return project.made &&
           project.Write("Scripts/Game/SparksPackage.json5", RetireSourceTicks, "{}") &&
           project.Write("Scripts/Game/Main.spark", RetireSourceTicks, "fn main") &&
           RetireProgramRelative(relative) && project.Write(relative, RetireNewerTicks, "{}");
}

// 문구를 원문 문맥으로 풀어 기대 글과 비교한다.
bool RetireShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

class RetireTestShaper final : public ui::TextShaper {
public:
    explicit RetireTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = RetireGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 연 내용을 두 번째 Application(대화상자 창)의 루트로 두는 가짜 모달 서비스다.
class RetireModalService final : public ui::ModalWindowService {
public:
    explicit RetireModalService(ui::Application& dialogApp) noexcept : dialogApp_(dialogApp) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&& request,
                                        const SharedPtr<ui::Element>& content) noexcept override {
        (void)request;
        if (failOpen) {
            return Result<ui::ModalWindowId>::Failure(ErrorCode::OutOfMemory);
        }

        if (!content || content->Parent()) {
            return Result<ui::ModalWindowId>::Failure(ErrorCode::InvalidArgument);
        }

        dialogApp_.SetRoot(content);
        ++opens;
        open = ++nextId_;
        return Result<ui::ModalWindowId>::Success(open);
    }

    Result<void> CloseModal(ui::ModalWindowId id) noexcept override {
        if (id == 0 || id != open) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        open = 0;
        closing_ = true;
        return Result<void>::Success();
    }

    // 닫힌 창의 내용을 뗀다(창 호스트는 다음 프레임에 뺀다).
    void Flush() noexcept {
        if (closing_ && open == 0) {
            dialogApp_.SetRoot({});
        }

        closing_ = false;
    }

    ui::ModalWindowId open = 0;
    int32 opens = 0;
    // 참이면 창을 열지 못한다(대화상자를 띄우지 못한 경우).
    bool failOpen = false;

private:
    ui::Application& dialogApp_;
    ui::ModalWindowId nextId_ = 0;
    bool closing_ = false;
};

// 메시지가 없는 시험 listing이다(Show Message Log 링크 대상만 된다).
class RetireEmptyListing final : public MessageLogListing {
public:
    uint64 Version() const noexcept override {
        return 0;
    }

    usize Count() const noexcept override {
        return 0;
    }

    MessageLogMessageView At(usize index) const noexcept override {
        (void)index;
        return {};
    }

    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override {
        (void)index;
        (void)out;
        return Result<void>::Success();
    }
};

// 진행 hub를 켜고 끈다(가장 먼저 만들어 가장 나중에 부순다 — 저장 compile 소멸이 작업을 끝낸다).
struct RetireHub {
    explicit RetireHub(Allocator& allocator) noexcept : snapshot(allocator) {
        ready = ProgressHub::Get().Initialize(allocator, {}).IsOk() &&
                ProgressHub::Get().Snapshot(snapshot, cursor).IsOk();
    }

    ~RetireHub() noexcept {
        if (ready) {
            ProgressHub::Get().Shutdown();
        }
    }

    RetireHub(const RetireHub&) = delete;
    RetireHub& operator=(const RetireHub&) = delete;

    // 지난 당김 뒤 처음 End 사건이다(없으면 nullptr).
    const ProgressEvent* PullEnd() noexcept {
        if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
            return nullptr;
        }

        for (const ProgressEvent& event : snapshot.events) {
            if (event.kind == ProgressEventKind::End) {
                return &event;
            }
        }

        return nullptr;
    }

    ProgressSnapshot snapshot;
    uint64 cursor = 0;
    bool ready = false;
};

// 저장 compile·알림 목록·Message Log 등록부·확인 대화상자를 단 시험대다.
struct RetireBench {
    explicit RetireBench(const char* tag) noexcept
        : hub(allocator), project(tag), save(allocator, process,
                                             {.projectDirectory = project.Root(),
                                              .projectName = RetireProjectName,
                                              .configuration = RetireConfiguration},
                                             RetireTool, RetireSdkRoot),
          app(allocator), dialogApp(allocator), registry(allocator) {
        process.resetOnStart = true;
        process.exitOnStop = true;
    }

    ~RetireBench() noexcept {
        if (retire) {
            retire->DetachWindow();
        }

        save.SetNotifications(nullptr);
        notifications.Detach();
        dialogApp.SetRoot({});
        app.SetRoot({});
    }

    RetireBench(const RetireBench&) = delete;
    RetireBench& operator=(const RetireBench&) = delete;

    bool Make() noexcept {
        if (!hub.ready || !FillRetireProject(project) || !save.Start(SparksSaveMode::Manual)) {
            return false;
        }

        save.Tick(now);
        auto madeShaper = SharedPtr<RetireTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
        auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
        auto modal = SharedPtr<RetireModalService>::TryMake(allocator, dialogApp);
        if (!madeShaper || !overlay || !box || !anchor || !modal) {
            return false;
        }

        shaper = madeShaper.Value();
        root = overlay.Value();
        opener = box.Value();
        menuAnchor = anchor.Value();
        service = modal.Value();
        auto madeList =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!madeList || !root->TryAddSlot(opener, 0) || !root->TryAddSlot(menuAnchor, 0) ||
            !root->TryAddSlot(madeList.Value(), 0)) {
            return false;
        }

        list = madeList.Value();
        app.SetClock(clock.Function());
        dialogApp.SetClock(clock.Function());
        if (!app.SetModalWindowService(service) || !dialogApp.SetModalWindowService(service)) {
            return false;
        }

        app.SetRoot(root);
        app.SetNotificationList(list);
        if (!Frame()) {
            return false;
        }

        notifications.Attach(list, EditorNotifications::ShowLogAction::CreateLambda(
                                       [this]() noexcept { ++showLogs; }));
        if (!registry.Register(RetireListingId, Text::FromValue("Sparks"), listing)) {
            return false;
        }

        notifications.SetMessageLogs(&registry);
        save.SetNotifications(&notifications);
        auto made = UniquePtr<ShellSparksRetire>::TryMake(allocator, allocator, shaper, save,
                                                          notifications);
        if (!made) {
            return false;
        }

        retire = Move(made.Value());
        retire->AttachWindow(opener);
        return process.starts == 0;
    }

    bool Frame() noexcept {
        service->Flush();
        app.BeginFrame();
        if (!app.UpdatePaintCache(ui::Geometry::Root(RetireArea, {}), 1)) {
            return false;
        }

        if (!dialogApp.GetRoot()) {
            return true;
        }

        dialogApp.BeginFrame();
        return static_cast<bool>(dialogApp.UpdatePaintCache(ui::Geometry::Root(RetireArea, {}), 1));
    }

    // 도구 출력 줄을 넣고 종료 코드로 끝낸 뒤 Tick으로 거둔다.
    void Finish(Span<const StringView> lines, uint32 exit) noexcept {
        for (const StringView line : lines) {
            process.Push(line);
        }

        process.Exit(exit);
        now += RetireLongWait;
        save.Tick(now);
    }

    // `--retire-ids` 뒤 인자다(없으면 빈 값).
    StringView RetireArgument() const noexcept {
        const ProjectRebuild& compile = save.Compile();
        for (usize index = 0; index + 1 < compile.ArgumentCountUsed(); ++index) {
            if (compile.Argument(index) == RetireOption) {
                return compile.Argument(index + 1);
            }
        }

        return {};
    }

    // 마지막 알림의 제목이 기대 글인지다.
    bool LastNoticeIs(StringView expected) const noexcept {
        const usize count = list->Count();
        return count != 0 && list->Item(count - 1)->TextElement() != nullptr &&
               list->Item(count - 1)->TextElement()->GetText() == expected;
    }

    // 마지막 알림의 부제다(없으면 빈 값).
    StringView LastSubText() const noexcept {
        const usize count = list->Count();
        if (count == 0 || list->Item(count - 1)->SubTextLabel() == nullptr) {
            return {};
        }

        return list->Item(count - 1)->SubTextLabel()->GetText();
    }

    // 마지막 알림의 링크 글이다(없으면 빈 값).
    StringView LastLink() const noexcept {
        const usize count = list->Count();
        if (count == 0 || list->Item(count - 1)->HyperlinkElement() == nullptr) {
            return {};
        }

        return list->Item(count - 1)->HyperlinkElement()->GetText();
    }

    // 진행 hub를 끈다(진행 작업 없이 도는 compile — 결과를 직접 알린다).
    void StopHub() noexcept {
        if (hub.ready) {
            ProgressHub::Get().Shutdown();
            hub.ready = false;
        }
    }

    SystemAllocator allocator;
    RetireHub hub;
    SparksScanProject project;
    FakeBuildProcess process;
    ShellSparksSave save;
    ui::ManualClock clock;
    ui::Application app;
    ui::Application dialogApp;
    SharedPtr<RetireTestShaper> shaper;
    SharedPtr<RetireModalService> service;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::SizeBox> opener;
    SharedPtr<ui::MenuAnchor> menuAnchor;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    MessageLogRegistry registry;
    RetireEmptyListing listing;
    UniquePtr<ShellSparksRetire> retire;
    double now = 0.0;
    uint32 showLogs = 0;
};

// 은퇴 항목 둘이다(같은 순서로 `--retire-ids`에 이어진다).
constexpr StringView RetireTwoEntries[] = {RetireFieldEntry, RetireTypeEntry};

// 두 S1005와 실패한 build로 진단 목록을 채운다(행 메뉴 시험의 재료).
bool FillLostDiagnostics(RetireBench& bench) noexcept {
    bench.save.CompileScripts();
    if (bench.process.starts == 0) {
        return false;
    }

    const StringView lines[] = {RetireLostDiagnostic, RetireOldDiagnostic, RetireBuildFailedTwo};
    bench.Finish(lines, 1);
    (void)bench.hub.PullEnd();
    return bench.save.Diagnostics().Diagnostics().Size() == 2;
}

// 행 메뉴를 지어 Retire ID 항목을 찾는다(없으면 nullptr).
ui::MenuRow* BuildRetireMenu(RetireBench& bench, Span<const usize> selected,
                             SharedPtr<ui::MenuPanel>& panel) noexcept {
    auto context =
        ui::MenuContext::ForElement(bench.allocator, *bench.root, bench.shaper, *bench.menuAnchor);
    if (!context) {
        return nullptr;
    }

    ui::MenuBuilder menu(context.Value(), bench.menuAnchor.Get());
    bench.retire->AddMenuEntry(menu, selected);
    auto made = menu.MakePanel();
    if (!made) {
        return nullptr;
    }

    panel = made.Value();
    for (usize index = 0; index < panel->ChildCount(); ++index) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
        if (row != nullptr && row->LabelText() == "Retire ID") {
            return row;
        }
    }

    return nullptr;
}

} // namespace

// 은퇴 요청(d4-D3): 꺼짐·빈 목록·빈 항목·상한·길이는 거절하고 아무것도 걸지 않는다. 쉬고 있으면 그
// 자리에서 `--retire-ids`로 돈다. 대기·도는 동안 둘째 요청은 Busy다. compile 중 요청은 끝난 뒤
// 조용한 시간 규칙대로, 다시 빌드 창이 붙잡은 동안은 놓을 때까지 기다린다.
TEST(ShellSparksSave_RetireRequests) {
    RetireBench bench("retire-requests");
    CHECK(bench.save.RequestRetire(RetireTwoEntries).Error() == ErrorCode::NotReady);
    REQUIRE(bench.Make());

    CHECK(bench.save.RequestRetire({}).Error() == ErrorCode::InvalidArgument);
    const StringView withEmpty[] = {RetireFieldEntry, StringView()};
    CHECK(bench.save.RequestRetire(withEmpty).Error() == ErrorCode::InvalidArgument);
    StringView many[RetireTooMany];
    for (StringView& entry : many) {
        entry = RetireFieldEntry;
    }

    CHECK(bench.save.RequestRetire(many).Error() == ErrorCode::CapacityExceeded);
    char longEntry[RetireTooLongBytes];
    memset(longEntry, 'a', sizeof(longEntry));
    const StringView tooLong[] = {StringView(longEntry, sizeof(longEntry))};
    CHECK(bench.save.RequestRetire(tooLong).Error() == ErrorCode::CapacityExceeded);
    CHECK(!bench.save.IsRetiring());
    CHECK(bench.process.starts == 0);

    // 쉬고 있으면 그 자리에서 돈다.
    REQUIRE(bench.save.RequestRetire(RetireTwoEntries));
    CHECK(bench.process.starts == 1);
    CHECK(bench.RetireArgument() == RetireArgumentList);
    CHECK(bench.save.IsRetiring());
    CHECK(bench.save.RequestRetire(RetireTwoEntries).Error() == ErrorCode::Busy);
    const StringView done[] = {RetireIdsTwo, RetireBuildClean};
    bench.Finish(done, 0);
    CHECK(!bench.save.IsRetiring());

    // 도는 compile 뒤에 돈다(그 compile은 은퇴하지 않는다).
    bench.save.CompileScripts();
    REQUIRE(bench.process.starts == 2);
    CHECK(bench.RetireArgument().IsEmpty());
    const StringView one[] = {RetireFieldEntry};
    REQUIRE(bench.save.RequestRetire(one));
    CHECK(bench.process.starts == 2);
    CHECK(bench.save.IsRetiring());
    const StringView clean[] = {RetireBuildClean};
    bench.Finish(clean, 0);
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    REQUIRE(bench.process.starts == 3);
    CHECK(bench.RetireArgument() == RetireFieldEntry);
    const StringView retiredOne[] = {RetireIdsOne, RetireBuildClean};
    bench.Finish(retiredOne, 0);

    // 다시 빌드 창이 붙잡은 동안은 기다린다.
    bench.save.HoldForRebuild();
    REQUIRE(bench.save.RequestRetire(one));
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    CHECK(bench.process.starts == 3);
    bench.save.ReleaseRebuild();
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    REQUIRE(bench.process.starts == 4);
    CHECK(bench.RetireArgument() == RetireFieldEntry);
    bench.Finish(retiredOne, 0);
    CHECK(!bench.save.IsRetiring());
}

// 결과 넷(d4-D4): 은퇴됨·성공은 성공 알림, 은퇴됨·compile 실패는 진행 실패 부제와 Show Message
// Log(이번 compile이 진단을 확정), 은퇴됨·취소는 사라지는 알림, 은퇴 안 됨은 진행 실패 부제와
// Show Log(build result 없음).
TEST(ShellSparksSave_RetireResultNotices) {
    RetireBench bench("retire-notices");
    REQUIRE(bench.Make());

    // 은퇴됨·성공(둘).
    REQUIRE(bench.save.RequestRetire(RetireTwoEntries));
    const StringView retired[] = {RetireIdsTwo, RetireBuildClean};
    bench.Finish(retired, 0);
    const ProgressEvent* ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Succeeded);
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs("2 stable IDs retired"));

    // 은퇴됨·하나.
    const StringView one[] = {RetireFieldEntry};
    REQUIRE(bench.save.RequestRetire(one));
    const StringView retiredOne[] = {RetireIdsOne, RetireBuildClean};
    bench.Finish(retiredOne, 0);
    (void)bench.hub.PullEnd();
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs("Stable ID retired"));
    const usize noticesBefore = bench.list->Count();

    // 은퇴됨·compile 실패: 진행 실패 하나이고(직접 알림 없음) 진단을 확정했다.
    REQUIRE(bench.save.RequestRetire(one));
    const StringView failed[] = {RetireIdsOne, RetireTypeDiagnostic, RetireBuildFailedOne};
    bench.Finish(failed, 1);
    ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(RetireShowsAs(ended->detail, "Stable IDs retired \xE2\x80\x94 compile failed"));
    CHECK(bench.save.FailedWithDiagnostics(ended->id));
    REQUIRE(bench.Frame());
    CHECK(bench.list->Count() == noticesBefore);

    // 은퇴됨·취소: 사라지는 알림이고 진행은 취소다.
    bench.process.exitOnStop = false;
    REQUIRE(bench.save.RequestRetire(one));
    bench.process.Push(RetireIdsOne);
    bench.save.HoldForRebuild();
    bench.process.Exit(project_build_test::StopExitCode);
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Cancelled);
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs("Stable IDs retired \xE2\x80\x94 the compile was cancelled"));
    bench.save.ReleaseRebuild();
    bench.process.exitOnStop = true;
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    const StringView clean[] = {RetireBuildClean};
    bench.Finish(clean, 0);
    (void)bench.hub.PullEnd();

    // 은퇴 안 됨: 러너 오류가 부제이고 build result가 없어 Show Log다.
    REQUIRE(bench.save.RequestRetire(one));
    const StringView refused[] = {RetireRunnerError};
    bench.Finish(refused, 1);
    ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(RetireShowsAs(ended->detail,
                        "Stable IDs not retired: Sparks: retiring the stable IDs failed (exit 1)"));
    CHECK(!bench.save.FailedWithDiagnostics(ended->id));
    CHECK(!bench.save.IsRetiring());
}

// 은퇴 안 됨의 진단 목록(d4 리뷰 S1): 은퇴 compile이 0으로 끝나도 은퇴를 보고하지 않았고 build
// result가 없으면 앞 목록을 두고 진행은 실패다. 출력이 없는 끝과 `retired`가 모자란 끝 둘이다.
TEST(ShellSparksSave_RetireKeepsDiagnosticsWhenNotRetired) {
    RetireBench bench("retire-kept");
    REQUIRE(bench.Make());
    REQUIRE(FillLostDiagnostics(bench));

    const StringView one[] = {RetireFieldEntry};
    REQUIRE(bench.save.RequestRetire(one));
    bench.Finish({}, 0);
    const ProgressEvent* ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(RetireShowsAs(ended->detail,
                        "Stable IDs not retired: the compile did not report the retired IDs"));
    CHECK(bench.save.Diagnostics().Diagnostics().Size() == RetireLostDiagnosticCount);
    CHECK(!bench.save.IsRetiring());

    REQUIRE(bench.save.RequestRetire(RetireTwoEntries));
    const StringView shortOf[] = {RetireIdsOne};
    bench.Finish(shortOf, 0);
    ended = bench.hub.PullEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(bench.save.Diagnostics().Diagnostics().Size() == RetireLostDiagnosticCount);
    CHECK(!bench.save.IsRetiring());
}

// 진행 작업 없이 직접 알림(d4-D4 끝 문단·d3-D3 링크 규칙): hub가 꺼지면 은퇴됨·compile 실패는 진행
// 제목·부제와 Show Message Log(이번 compile이 진단을 확정), 은퇴 안 됨은 Show Log(앞 목록을 둠)다.
// 은퇴 안 됨·취소는 알림이 없다.
TEST(ShellSparksSave_RetireNoticesWithoutProgress) {
    RetireBench bench("retire-direct");
    REQUIRE(bench.Make());
    bench.StopHub();
    const StringView one[] = {RetireFieldEntry};

    REQUIRE(bench.save.RequestRetire(one));
    const StringView failed[] = {RetireIdsOne, RetireTypeDiagnostic, RetireBuildFailedOne};
    bench.Finish(failed, 1);
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs(RetireNoticeTitle));
    CHECK(bench.LastSubText() == "Stable IDs retired \xE2\x80\x94 compile failed");
    CHECK(bench.LastLink() == RetireShowMessageLog);

    REQUIRE(bench.save.RequestRetire(one));
    const StringView refused[] = {RetireRunnerError};
    bench.Finish(refused, 1);
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs(RetireNoticeTitle));
    CHECK(bench.LastSubText() ==
          "Stable IDs not retired: Sparks: retiring the stable IDs failed (exit 1)");
    CHECK(bench.LastLink() == RetireShowLog);
    const usize noticesBefore = bench.list->Count();

    // 은퇴 안 됨·취소: 알림이 없다.
    bench.process.exitOnStop = false;
    REQUIRE(bench.save.RequestRetire(one));
    bench.save.HoldForRebuild();
    bench.process.Exit(project_build_test::StopExitCode);
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    CHECK(!bench.save.IsRetiring());
    REQUIRE(bench.Frame());
    CHECK(bench.list->Count() == noticesBefore);
    bench.save.ReleaseRebuild();
    bench.process.exitOnStop = true;
    bench.now += RetireLongWait;
    bench.save.Tick(bench.now);
    const StringView clean[] = {RetireBuildClean};
    bench.Finish(clean, 0);
}

// 버려지는 은퇴의 알림(d4-D3·d4 리뷰 S2): 도구를 시작하지 못하면, 대기 중 저장 compile이 꺼지면
// 실패 알림이고 은퇴는 풀린다.
TEST(ShellSparksSave_RetireDroppedNotices) {
    RetireBench bench("retire-dropped");
    REQUIRE(bench.Make());
    const StringView one[] = {RetireFieldEntry};

    // 시작 실패.
    bench.process.startStatus = {.code = platform::FileCode::NotFound, .nativeError = 0};
    REQUIRE(bench.save.RequestRetire(one));
    CHECK(!bench.save.IsRetiring());
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs(RetireNoticeTitle));
    CHECK(bench.LastSubText().StartsWith("Stable IDs not retired: "));
    CHECK(bench.LastLink() == RetireShowLog);
    bench.process.startStatus = {};

    // 도는 compile 뒤에 대기하던 은퇴가 프로젝트 폴더 삭제로 버려진다.
    bench.save.CompileScripts();
    REQUIRE(bench.process.starts == 2);
    REQUIRE(bench.save.RequestRetire(one));
    CHECK(bench.save.IsRetiring());
    platform::DirectoryChange removed;
    removed.kind = platform::DirectoryChangeKind::RootRemoved;
    removed.entry = platform::DirectoryEntryKind::Unknown;
    removed.path = "";
    (void)bench.save.NoteChange(removed, bench.now);
    CHECK(!bench.save.IsRetiring());
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs(RetireNoticeTitle));
    CHECK(bench.LastSubText() == "Stable IDs not retired: Sparks compiles were turned off");
    const StringView clean[] = {RetireBuildClean};
    bench.Finish(clean, 0);
    CHECK(bench.process.starts == 2);
}

// 확인 대화상자(d4-D2): 본문(하나·여럿), Cancel은 도구를 시작하지 않고, Retire는 `--retire-ids`로
// 돈다. 물음이 열린 동안 둘째 요청은 버린다. 띄우지 못하면 거절 알림이다(d4 리뷰 N2). 창이 없으면
// 묻지 않는다.
TEST(ShellSparksRetire_ConfirmStartsRetireCompile) {
    RetireBench bench("retire-confirm");
    REQUIRE(bench.Make());
    ShellSparksRetire& retire = *bench.retire;

    const StringView one[] = {RetireFieldEntry};
    retire.Confirm(one);
    REQUIRE(retire.IsPrompting());
    CHECK(RetireShowsAs(retire.PromptMessage(),
                        "Retire the stable ID 'Game/Hero.Health'? Saved data that uses it will no "
                        "longer load into this field."));
    REQUIRE(bench.Frame());
    REQUIRE(retire.Prompt()->PressButton(RetirePromptCancelIndex));
    REQUIRE(bench.Frame());
    CHECK(!retire.IsPrompting());
    CHECK(bench.process.starts == 0);

    retire.Confirm(RetireTwoEntries);
    REQUIRE(retire.IsPrompting());
    CHECK(RetireShowsAs(retire.PromptMessage(),
                        "Retire 2 stable IDs? Saved data that uses them will no longer load into "
                        "those fields.\nGame/Hero.Health\nGame/Old"));
    // 열린 동안의 둘째 요청은 버린다(본문이 그대로다).
    retire.Confirm(one);
    CHECK(bench.service->opens == 2);
    REQUIRE(bench.Frame());
    REQUIRE(retire.Prompt()->PressButton(RetirePromptRetireIndex));
    REQUIRE(bench.Frame());
    CHECK(!retire.IsPrompting());
    REQUIRE(bench.process.starts == 1);
    CHECK(bench.RetireArgument() == RetireArgumentList);
    const StringView retired[] = {RetireIdsTwo, RetireBuildClean};
    bench.Finish(retired, 0);
    (void)bench.hub.PullEnd();

    // 띄우지 못하면 거절 알림이고 은퇴하지 않는다.
    bench.service->failOpen = true;
    retire.Confirm(one);
    CHECK(!retire.IsPrompting());
    CHECK(bench.process.starts == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.LastNoticeIs("The stable IDs could not be retired (OutOfMemory)"));
    bench.service->failOpen = false;

    // 창을 떼면 묻지 않는다(은퇴하지 않는다).
    retire.DetachWindow();
    retire.Confirm(one);
    CHECK(!retire.IsPrompting());
    CHECK(bench.process.starts == 1);
}

// 행 메뉴(d4-D1): 은퇴 항목이 있는 진단만, 같은 항목은 한 번이다. 없으면 항목이 없다. 상한을
// 넘거나 은퇴가 도는 동안은 비활성이고 까닭이 툴팁이다. 메뉴를 연 뒤 목록이 바뀌면 누름은 묻지
// 않는다(d3 재리뷰 N1).
TEST(ShellSparksRetire_MenuEntry) {
    RetireBench bench("retire-menu");
    REQUIRE(bench.Make());
    ShellSparksRetire& retire = *bench.retire;
    CHECK(retire.BlockedReason(1).IsEmpty());
    CHECK(RetireShowsAs(retire.BlockedReason(RetireTooMany),
                        "Select at most 16 IDs to retire at once"));
    REQUIRE(FillLostDiagnostics(bench));

    SharedPtr<ui::MenuPanel> panel;
    const usize both[] = {0, 1, 0};
    ui::MenuRow* row = BuildRetireMenu(bench, both, panel);
    REQUIRE(row != nullptr);
    CHECK(retire.MenuEntryCount() == 2);
    CHECK(row->IsEnabled());
    CHECK(row->HasToolTip());

    // 범위 밖 index는 건너뛴다. 은퇴 항목이 없으면 항목이 없다.
    const usize outside[] = {7};
    CHECK(BuildRetireMenu(bench, outside, panel) == nullptr);

    // 누르면 묻는다. 목록이 바뀐 뒤 누르면 묻지 않는다.
    row = BuildRetireMenu(bench, both, panel);
    REQUIRE(row != nullptr);
    bench.save.CompileScripts();
    REQUIRE(bench.process.starts == 2);
    const StringView changed[] = {RetireLostDiagnostic, RetireBuildFailedOne};
    bench.Finish(changed, 1);
    (void)bench.hub.PullEnd();
    row->Invoke();
    CHECK(!retire.IsPrompting());

    const usize first[] = {0};
    row = BuildRetireMenu(bench, first, panel);
    REQUIRE(row != nullptr);
    row->Invoke();
    REQUIRE(retire.IsPrompting());
    REQUIRE(bench.Frame());
    REQUIRE(retire.Prompt()->PressButton(RetirePromptRetireIndex));
    REQUIRE(bench.Frame());
    REQUIRE(bench.process.starts == 3);
    CHECK(bench.RetireArgument() == RetireFieldEntry);

    // 은퇴가 도는 동안 항목은 비활성이고 까닭이 툴팁이다.
    CHECK(RetireShowsAs(retire.BlockedReason(1), "Stable IDs are being retired"));
    row = BuildRetireMenu(bench, first, panel);
    REQUIRE(row != nullptr);
    CHECK(!row->IsEnabled());
    const StringView retiredOne[] = {RetireIdsOne, RetireBuildClean};
    bench.Finish(retiredOne, 0);
    (void)bench.hub.PullEnd();
    CHECK(retire.BlockedReason(1).IsEmpty());
}

} // namespace shell_sparks_retire_tests_file
