#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Frame.h>

// 셸 확장·패널 등록부 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.2절 STD46·22.4절
// 4): 셸 실행 전 등록을 Attach가 배치 자리(같은 탭 묶음)에 연다, 실행 중 등록은 바로 연다, 토큰을
// 놓으면 닫고 빼며 남은 spawner로 다시 열어도 내용 함수를 부르지 않는다, 같은 id 재등록은 spawner를
// 다시 쓴다, 셸 패널과 겹친 id는 그 확장만 빠진다, 배치 자리가 없으면 따로 연다, self-test
// 검사(문맥에 등록부를 채운다), 열지 않는 확장(openOnRegister 거짓)은 등록만 하고 셸 검사는 닫혀
// 있는지 본다.
using namespace rocks;

namespace shell_extensions_tests_file {

using editor::PanelContentFactory;
using editor::PanelContext;
using editor::PanelDesc;
using editor::PanelExtension;
using editor::PanelLabelFactory;
using editor::PanelRegistry;
using editor::PanelSelfCheck;
using editor::ShellExtensions;
using editor::ShellExtensionToken;

namespace {

constexpr StringView LogId = "Log";
constexpr StringView BrowserId = "Browser";
constexpr StringView LoneId = "Lone";

struct Counters {
    uint32 made = 0;
    uint32 checked = 0;
    bool checkPasses = true;
    // 마지막 검사가 받은 문맥의 scratchProject다.
    bool scratch = false;
    // 마지막 검사가 받은 문맥에 셸 등록부가 있었는지다.
    bool sawPanels = false;
};

PanelLabelFactory MakeLabels(Allocator& allocator) noexcept {
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels](StringView, const ui::FontStyle&) noexcept -> Result<SharedPtr<ui::TextLabel>> {
            return SharedPtr<ui::TextLabel>::TryMake(*labels, *labels);
        });
}

PanelContentFactory MakeContent(Counters& counters) noexcept {
    Counters* target = &counters;
    return PanelContentFactory::CreateLambda(
        [target](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            ++target->made;
            auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(frame.Value());
        });
}

PanelExtension MakeExtension(StringView id, StringView relativeTo, Counters& counters) noexcept {
    Counters* target = &counters;
    return PanelExtension{
        .panel = {.id = id,
                  .displayName = {"Test.ShellExtensions", "Panel.Name", "Test Panel"},
                  .owner = "TestModule",
                  .makeContent = MakeContent(counters)},
        .placement = {.relativeTo = relativeTo, .side = ui::DockSide::Center},
        .lease = {},
        .selfCheck = PanelSelfCheck::CreateLambda(
            [target](ui::Element&, const editor::PanelSelfCheckContext& context) noexcept {
                ++target->checked;
                target->scratch = context.scratchProject;
                target->sawPanels = context.panels != nullptr;
                return target->checkPasses;
            })};
}

// 셸 패널 하나(Log)를 연 등록부 장면이다.
struct ShellScene {
    explicit ShellScene(Allocator& allocator) noexcept
        : texts(TextContextSnapshot::Source()),
          area(SharedPtr<ui::DockManager>::TryMake(allocator, allocator)) {
    }

    bool Start(Allocator& allocator) noexcept {
        if (!area) {
            return false;
        }

        auto made = UniquePtr<PanelRegistry>::TryMake(allocator, allocator, *area.Value(), texts,
                                                      MakeLabels(allocator));
        if (!made) {
            return false;
        }

        panels = Move(made.Value());
        return panels->Register({.id = LogId,
                                 .displayName = {"Test.ShellExtensions", "Panel.Log", "Log"},
                                 .owner = "Shell",
                                 .makeContent = MakeContent(logCounters)}) &&
               panels->Open(LogId);
    }

    ui::DockManager& Area() noexcept {
        return *area.Value();
    }

    TextContextSnapshot texts;
    Result<SharedPtr<ui::DockManager>> area;
    Counters logCounters;
    UniquePtr<PanelRegistry> panels;
};

} // namespace

TEST(ShellExtensions_AttachAndRelease) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    Counters browser;
    ShellExtensions extensions(allocator);

    // 잘못된 등록과 같은 id.
    PanelExtension empty = MakeExtension({}, LogId, browser);
    CHECK(extensions.RegisterPanel(Move(empty)).Error() == ErrorCode::InvalidArgument);
    auto token = extensions.RegisterPanel(MakeExtension(BrowserId, LogId, browser));
    REQUIRE(token);
    CHECK(extensions.RegisterPanel(MakeExtension(BrowserId, LogId, browser)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(extensions.PanelCount() == 1 && extensions.PanelIdAt(0) == BrowserId);
    // 셸 실행 전에는 등록부에 없다.
    CHECK(panels.Count() == 1 && !panels.IsOpen(BrowserId));

    extensions.Attach(panels);
    CHECK(panels.Count() == 2 && panels.IsOpen(BrowserId));
    // 같은 탭 묶음: 한쪽을 앞으로 하면 다른 쪽은 뒤다.
    REQUIRE(area.ActivateTab(LogId));
    CHECK(area.IsActive(LogId) && !area.IsActive(BrowserId));
    REQUIRE(area.ActivateTab(BrowserId));
    CHECK(area.IsActive(BrowserId) && !area.IsActive(LogId));
    CHECK(browser.made >= 1 && panels.Content(BrowserId));

    // self-test 검사: 자리와 내용, selfCheck 결과, 문맥 전달.
    CHECK(extensions.RunSelfChecks(area, {.scratchProject = true}));
    CHECK(browser.checked == 1 && browser.scratch && browser.sawPanels);
    browser.checkPasses = false;
    CHECK(!extensions.RunSelfChecks(area, {}));
    CHECK(!browser.scratch);
    browser.checkPasses = true;

    // 토큰을 놓으면 닫고 등록부·확장 목록에서 뺀다. 남은 spawner로 다시 열어도 내용 함수를
    // 부르지 않는다.
    token.Value().Reset();
    CHECK(!token.Value().IsActive() && extensions.PanelCount() == 0);
    CHECK(panels.Count() == 1 && !panels.IsOpen(BrowserId) && !area.IsOpen(BrowserId));
    const uint32 madeBefore = browser.made;
    CHECK(!area.OpenTab(BrowserId).IsOk());
    CHECK(browser.made == madeBefore && !area.IsOpen(BrowserId));

    // 실행 중 같은 id를 다시 등록하면 spawner를 다시 쓰고 바로 연다.
    auto again = extensions.RegisterPanel(MakeExtension(BrowserId, LogId, browser));
    REQUIRE(again);
    CHECK(panels.Count() == 2 && panels.IsOpen(BrowserId));
    REQUIRE(area.ActivateTab(BrowserId));
    CHECK(browser.made > madeBefore);

    again.Value().Reset();
    extensions.Detach();
}

TEST(ShellExtensions_AttachFailures) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters clash;
    Counters lone;
    ShellExtensions extensions(allocator);
    // 셸 패널과 같은 id는 Attach에서 그 확장만 빠진다(Error). 배치 자리가 없는 확장은 따로 연다.
    auto clashing = extensions.RegisterPanel(MakeExtension(LogId, {}, clash));
    auto alone = extensions.RegisterPanel(MakeExtension(LoneId, "Missing", lone));
    REQUIRE(clashing && alone);
    extensions.Attach(panels);
    CHECK(panels.Count() == 2 && panels.IsOpen(LoneId));
    CHECK(clash.made == 0);
    // 빠진 확장이 있으면 self-test는 실패다(셸 패널 Log 내용에 확장 검사를 부르지 않는다).
    CHECK(!extensions.RunSelfChecks(scene.Area(), {}));
    CHECK(clash.checked == 0 && lone.checked == 1);

    // 빠진 확장의 토큰을 놓아도 같은 id의 셸 패널은 그대로다.
    clashing.Value().Reset();
    CHECK(panels.Count() == 2 && panels.IsOpen(LogId));
    alone.Value().Reset();
    CHECK(panels.Count() == 1 && panels.IsOpen(LogId) && !panels.IsOpen(LoneId));
    extensions.Detach();
}

TEST(ShellExtensions_RegisterWithoutOpening) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    Counters browser;
    Counters lone;
    ShellExtensions extensions(allocator);

    // 셸 실행 전 등록: Attach가 등록부에만 올리고 열지 않는다(내용도 만들지 않는다).
    PanelExtension closed = MakeExtension(BrowserId, LogId, browser);
    closed.openOnRegister = false;
    auto token = extensions.RegisterPanel(Move(closed));
    REQUIRE(token);
    extensions.Attach(panels);
    CHECK(panels.Count() == 2 && panels.IsRegistered(BrowserId) && !panels.IsOpen(BrowserId));
    CHECK(browser.made == 0);
    CHECK(!panels.IsRegistered(LoneId));

    // 셸 검사는 닫혀 있는지만 보고 selfCheck를 부르지 않는다. 문맥에 등록부를 채운다.
    CHECK(extensions.RunSelfChecks(area, {}));
    CHECK(browser.checked == 0);

    // 실행 중 등록도 열지 않는다. 사용자가 열면(Window 메뉴) 내용을 만든다.
    PanelExtension later = MakeExtension(LoneId, {}, lone);
    later.openOnRegister = false;
    auto lateToken = extensions.RegisterPanel(Move(later));
    REQUIRE(lateToken);
    CHECK(panels.IsRegistered(LoneId) && !panels.IsOpen(LoneId) && lone.made == 0);
    REQUIRE(panels.Open(BrowserId));
    REQUIRE(area.ActivateTab(BrowserId));
    CHECK(browser.made >= 1 && panels.IsOpen(BrowserId));
    // 열린 뒤의 셸 검사는 실패다(처음 닫혀 있어야 한다).
    CHECK(!extensions.RunSelfChecks(area, {}));

    lateToken.Value().Reset();
    token.Value().Reset();
    CHECK(panels.Count() == 1 && !panels.IsRegistered(BrowserId));
    extensions.Detach();
}

} // namespace shell_extensions_tests_file
