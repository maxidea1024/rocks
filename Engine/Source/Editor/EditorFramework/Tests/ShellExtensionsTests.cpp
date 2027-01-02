#include "../Private/Shell/ShellPanelMenus.h"

#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/CultureTag.h>
#include <Localization/Catalog.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <Tags/TagDictionary.h>
#include <RenderData/ViewDesc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 셸 확장·패널 등록부 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.2절 STD46·22.4절
// 4): 셸 실행 전 등록을 Attach가 배치 자리(같은 탭 묶음)에 연다, 실행 중 등록은 바로 연다, 토큰을
// 놓으면 닫고 빼며 남은 spawner로 다시 열어도 내용 함수를 부르지 않는다, 같은 id 재등록은 spawner를
// 다시 쓴다, 셸 패널과 겹친 id는 그 확장만 빠진다, 배치 자리가 없으면 따로 연다, self-test
// 검사(문맥에 등록부를 채운다), 열지 않는 확장(openOnRegister 거짓)은 등록만 하고 셸 검사는 닫혀
// 있는지 본다. 표시 이름은 Text다(Docs/Design/Localization 9.2c절 LZ2c2): 탭 머리 레이블이 이름에
// 묶여 호스트 언어를 따르고, 빈 이름은 거부하며, 확장 등록부는 이름을 복제해 올린다.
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
constexpr StringView ClosedId = "Closed";

struct Counters {
    uint32 made = 0;
    uint32 checked = 0;
    bool checkPasses = true;
    // 마지막 검사가 받은 문맥의 scratchProject다.
    bool scratch = false;
    // 마지막 검사가 받은 문맥에 셸 등록부가 있었는지다.
    bool sawPanels = false;
};

// 표시 이름 언어 시험의 문구다(번역 자리 하나).
constexpr TextId PanelNameId{0x4C5A32433250414EULL, 1};
constexpr uint64 PanelNameRevision = 1;
constexpr const char* PanelNameSource = "Log";
constexpr const char* PanelNameGerman = "Protokoll";
constexpr TextLiteral TestPanelName = Loc("ShellExtensionsTests.Panel.Name", "Test Panel");
constexpr TextLiteral PanelToolTipText =
    Loc("ShellExtensionsTests.Panel.ToolTip", "Opens the test panel.");
// 언어 시험의 화면 크기다(논리 픽셀).
constexpr Vec2 PanelTestViewport{400, 300};

// 코드 포인트마다 한 칸인 글꼴 대역이다(배치·글자만 본다 — EditorTests는 UiFramework 시험 도구를
// 싣지 않는다).
constexpr float PanelTestGlyphAdvance = 8.0f;

class PanelTestShaper final : public ui::TextShaper {
public:
    explicit PanelTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = PanelTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

SharedPtr<ui::TextShaper> MakePanelShaper(Allocator& allocator) noexcept {
    auto shaper = SharedPtr<PanelTestShaper>::TryMake(allocator, allocator);
    return shaper ? SharedPtr<ui::TextShaper>(shaper.Value()) : SharedPtr<ui::TextShaper>();
}

// 시험이 문맥을 바꿔 끼우는 공급자다(Application보다 오래 산다 — 먼저 선언).
class PanelTextContextProvider final : public TextContextProvider {
public:
    explicit PanelTextContextProvider(Allocator& allocator) noexcept
        : changed_(allocator), current_(TextContextSnapshot::Source()) {
    }

    void Set(const TextContextSnapshot& context) noexcept {
        current_ = context;
    }

    TextContextSnapshot Acquire() const noexcept override {
        return current_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

private:
    MulticastDelegate<void(uint64)> changed_;
    TextContextSnapshot current_;
};

// language catalog 하나짜리 문맥이다(만들지 못하면 Fatal).
TextContextSnapshot MakePanelTextContext(const char* language,
                                         Span<const CatalogEntry> entries) noexcept {
    auto catalog = CatalogSnapshot::Create(language, 1, entries);
    if (!catalog) {
        platform::Fatal("The test catalog could not be created");
    }

    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    if (!context) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(context.Value());
}

Text MakePanelName() noexcept {
    auto text = Text::Localized(PanelNameId, PanelNameRevision, PanelNameSource);
    if (!text) {
        platform::Fatal("The test panel name could not be created");
    }

    return Move(text.Value());
}

// 셸처럼 이름을 레이블에 묶는다(MakeStyledLabel — 셸 레이블 factory와 같은 계약).
PanelLabelFactory MakeLabels(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept {
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels, shaper](const Text& text, const ui::FontStyle& style) noexcept {
            return ui::MakeStyledLabel(*labels, shaper, text, style);
        });
}

const ui::TextLabel* FindLabel(const ui::Element& element) noexcept {
    if (const ui::TextLabel* label = ui::ElementCast<ui::TextLabel>(&element)) {
        return label;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (const ui::TextLabel* found = FindLabel(*element.ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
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
                  .displayName = TestPanelName,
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
        : area(SharedPtr<ui::DockManager>::TryMake(allocator, allocator)),
          shaper(MakePanelShaper(allocator)) {
    }

    bool Start(Allocator& allocator) noexcept {
        if (!area || !shaper) {
            return false;
        }

        auto made = UniquePtr<PanelRegistry>::TryMake(allocator, allocator, *area.Value(),
                                                      MakeLabels(allocator, shaper),
                                                      editor::PanelServices{.shaper = shaper});
        if (!made) {
            return false;
        }

        panels = Move(made.Value());
        return panels->Register({.id = LogId,
                                 .displayName = Loc("ShellExtensionsTests.Panel.Log", "Log"),
                                 .owner = "Shell",
                                 .makeContent = MakeContent(logCounters)}) &&
               panels->Open(LogId);
    }

    ui::DockManager& Area() noexcept {
        return *area.Value();
    }

    Result<SharedPtr<ui::DockManager>> area;
    SharedPtr<ui::TextShaper> shaper;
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

// 패널을 열거나 앞으로 가져오면 패널 영역이 든 메이저 탭을 앞으로 부른다(RocksStrata 43.4.4절).
TEST(PanelRegistry_OpeningAPanelRevealsItsArea) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    int revealed = 0;
    scene.panels->SetAreaRevealer(
        Delegate<void()>::CreateLambda([&revealed]() noexcept { ++revealed; }));
    REQUIRE(scene.panels->Open(LogId));
    CHECK(revealed == 1);
    REQUIRE(scene.panels->Close(LogId));
    CHECK(revealed == 1);
    CHECK(!scene.panels->Open("Missing"));
    CHECK(revealed == 1);
    REQUIRE(scene.panels->Open(LogId));
    CHECK(revealed == 2);

    scene.panels->SetAreaRevealer({});
    REQUIRE(scene.panels->Open(LogId));
    CHECK(revealed == 2);
}

// 셸 에셋 세션 걸기다(Docs/Design/MaterialEditor 5.8절 ME1d 세부 1): 걸기 전 null, 건 뒤 그 세션,
// Detach 뒤 null.
TEST(ShellExtensions_AttachAssetSession) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    editor::EditorAssetSession session(allocator);
    CHECK(extensions.AssetSession() == nullptr);

    extensions.AttachAssetSession(&session);
    CHECK(extensions.AssetSession() == &session);

    extensions.Detach();
    CHECK(extensions.AssetSession() == nullptr);
}

// 엔진 재료 걸기다(Docs/Design/AudioSystem 3.60.5절): 걸기 전과 Detach 뒤에는 비어 있다.
TEST(ShellExtensions_AttachEngineContext) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    CHECK(extensions.EngineContext().settings == nullptr);
    CHECK(extensions.EngineContext().tags == nullptr);

    tags::TagDictionary dictionary(allocator);
    extensions.AttachEngineContext({.tags = &dictionary});
    CHECK(extensions.EngineContext().settings == nullptr);
    CHECK(extensions.EngineContext().tags == &dictionary);

    extensions.Detach();
    CHECK(extensions.EngineContext().tags == nullptr);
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

// Attach 게시 순서다(Docs/Design/RocksStrata 22장 22.4절 4): 기준 확장보다 먼저 등록된 확장도 기준
// 확장 뒤에 올라 그 옆(같은 탭 묶음)에 열리고, 열지 않는 확장의 닫힌 자리도 기준 확장 옆이다.
// 기준이 순환하면 순환에 든 것 중 등록이 앞선 하나를 올려 끊고, 순환 밖 확장은 제 기준 옆이다.
TEST(ShellExtensions_AttachFollowsPlacementOrder) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    Counters lone;
    Counters browser;
    Counters closed;
    ShellExtensions extensions(allocator);

    // Lone(기준 Browser)과 닫힌 Closed(기준 Browser)를 Browser(기준 Log)보다 먼저 등록한다.
    auto early = extensions.RegisterPanel(MakeExtension(LoneId, BrowserId, lone));
    PanelExtension closedPanel = MakeExtension(ClosedId, BrowserId, closed);
    closedPanel.openOnRegister = false;
    auto closedToken = extensions.RegisterPanel(Move(closedPanel));
    auto target = extensions.RegisterPanel(MakeExtension(BrowserId, LogId, browser));
    REQUIRE(early && closedToken && target);
    extensions.Attach(panels);
    REQUIRE(panels.IsOpen(LoneId) && panels.IsOpen(BrowserId) && !panels.IsOpen(ClosedId));

    // 셋(Log·Browser·Lone)이 같은 탭 묶음이다.
    REQUIRE(area.ActivateTab(LoneId));
    CHECK(area.IsActive(LoneId) && !area.IsActive(BrowserId) && !area.IsActive(LogId));
    REQUIRE(area.ActivateTab(BrowserId));
    CHECK(area.IsActive(BrowserId) && !area.IsActive(LoneId));

    // 닫힌 Closed는 선언된 자리(Browser 옆)로 열린다.
    REQUIRE(panels.Open(ClosedId));
    REQUIRE(area.ActivateTab(ClosedId));
    CHECK(area.IsActive(ClosedId) && !area.IsActive(BrowserId));

    closedToken.Value().Reset();
    early.Value().Reset();
    target.Value().Reset();
    extensions.Detach();
}

TEST(ShellExtensions_AttachPlacementCycleOpensAll) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters lone;
    Counters browser;
    Counters outside;
    ShellExtensions extensions(allocator);
    // Closed(기준 Browser)가 먼저 등록되고, Browser·Lone은 서로를 기준으로 한다. 순환은 등록이
    // 앞선 Browser 하나를 올려 끊고(기준 Lone이 아직 없어 따로 열린다), 순환 밖 Closed는 Browser
    // 옆에 오른다.
    auto outer = extensions.RegisterPanel(MakeExtension(ClosedId, BrowserId, outside));
    auto first = extensions.RegisterPanel(MakeExtension(BrowserId, LoneId, browser));
    auto second = extensions.RegisterPanel(MakeExtension(LoneId, BrowserId, lone));
    REQUIRE(outer && first && second);
    extensions.Attach(panels);
    REQUIRE(panels.IsOpen(LoneId) && panels.IsOpen(BrowserId) && panels.IsOpen(ClosedId));
    ui::DockManager& area = scene.Area();
    REQUIRE(area.ActivateTab(ClosedId));
    CHECK(area.IsActive(ClosedId) && !area.IsActive(BrowserId) && !area.IsActive(LoneId));
    REQUIRE(area.ActivateTab(BrowserId));
    CHECK(area.IsActive(BrowserId) && !area.IsActive(ClosedId));
    outer.Value().Reset();
    first.Value().Reset();
    second.Value().Reset();
    extensions.Detach();
}

// 올리지 못한 확장(셸 패널과 같은 id — AlreadyExists)을 기준으로 하는 확장은 기다리다 막히지 않고
// 기준 id가 가리키는 열린 셸 패널 옆에 오른다.
TEST(ShellExtensions_AttachDoesNotWaitForFailedTarget) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters lone;
    Counters clash;
    ShellExtensions extensions(allocator);
    auto dependent = extensions.RegisterPanel(MakeExtension(LoneId, LogId, lone));
    auto clashing = extensions.RegisterPanel(MakeExtension(LogId, {}, clash));
    REQUIRE(dependent && clashing);
    extensions.Attach(panels);
    REQUIRE(panels.IsOpen(LoneId));
    CHECK(clash.made == 0);
    ui::DockManager& area = scene.Area();
    REQUIRE(area.ActivateTab(LoneId));
    CHECK(area.IsActive(LoneId) && !area.IsActive(LogId));
    dependent.Value().Reset();
    clashing.Value().Reset();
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

    // 셸 검사는 닫혀 있는지 보고, selfCheck가 있으면 메뉴 항목과 같은 길(등록부 Open)로 열어 부른
    // 뒤 탭을 닫는다(31장 세부 15). 문맥에 등록부를 채운다.
    CHECK(extensions.RunSelfChecks(area, {}));
    CHECK(browser.checked == 1 && browser.made == 1 && !panels.IsOpen(BrowserId));

    // 실행 중 등록도 열지 않는다. selfCheck가 없으면 셸 검사도 열지 않는다.
    PanelExtension later = MakeExtension(LoneId, {}, lone);
    later.openOnRegister = false;
    later.selfCheck = {};
    auto lateToken = extensions.RegisterPanel(Move(later));
    REQUIRE(lateToken);
    CHECK(panels.IsRegistered(LoneId) && !panels.IsOpen(LoneId) && lone.made == 0);
    CHECK(extensions.RunSelfChecks(area, {}));
    CHECK(browser.checked == 2 && lone.made == 0 && !panels.IsOpen(LoneId));
    // 사용자가 열면(Window 메뉴) 내용을 만든다.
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

// 등록부의 자리 넘기기다(Docs/Design/RocksStrata 20.10절 STD162): 탭 내용 문맥의 host는 등록부,
// panel은 그 id다. MakeContent는 준 host·panel로 새 내용을 만들고 탭 내용 기록(Content)을 바꾸지
// 않는다. Reveal은 Open과 같다. 없는 id는 둘 다 NotFound다.
TEST(ShellExtensions_PanelContextCarriesHost) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;

    struct Seen {
        uint32 made = 0;
        editor::PanelHost* host = nullptr;
        StringView panel{};
    };

    Seen seen;
    Seen* target = &seen;
    REQUIRE(panels.Register(
        {.id = BrowserId,
         .displayName = TestPanelName,
         .owner = "TestModule",
         .makeContent = PanelContentFactory::CreateLambda(
             [target](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                 ++target->made;
                 target->host = context.host;
                 target->panel = context.panel;
                 auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
                 if (!frame) {
                     return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
                 }

                 return Result<SharedPtr<ui::Element>>::Success(frame.Value());
             })}));

    REQUIRE(panels.Reveal(BrowserId));
    REQUIRE(scene.Area().ActivateTab(BrowserId));
    CHECK(seen.made >= 1 && seen.host == &panels && seen.panel == BrowserId);
    const SharedPtr<ui::Element> tab = panels.Content(BrowserId);
    REQUIRE(tab);

    const uint32 before = seen.made;
    auto drawer = panels.MakeContent(BrowserId, allocator, nullptr, StringView());
    REQUIRE(drawer);
    CHECK(seen.made == before + 1 && seen.host == nullptr && seen.panel.IsEmpty());
    CHECK(drawer.Value().Get() != tab.Get() && panels.Content(BrowserId).Get() == tab.Get());

    CHECK(panels.MakeContent(LoneId, allocator, nullptr, StringView()).Error() ==
          ErrorCode::NotFound);
    CHECK(panels.Reveal(LoneId).Error() == ErrorCode::NotFound);
}

// 탭 머리 레이블은 등록한 이름 Text에 묶여 호스트 언어를 따른다(탭을 다시 열지 않는다).
// DisplayNameAt은 등록한 Text다(Window 메뉴 항목이 묶는다 — 넘는 번호는 빈 값).
TEST(ShellExtensions_PanelTabHeaderFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    PanelTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app(allocator);
    app.SetClock(clock.Function());
    app.SetTextContextProvider(&provider);
    const SharedPtr<ui::TextShaper> shaper = MakePanelShaper(allocator);
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && area && host);
    PanelRegistry panels(allocator, *area.Value(), MakeLabels(allocator, shaper));
    Counters counters;
    REQUIRE(panels.Register({.id = LogId,
                             .displayName = MakePanelName(),
                             .owner = "Shell",
                             .makeContent = MakeContent(counters)}));
    REQUIRE(panels.Open(LogId));
    REQUIRE(host.Value()->TryAddChild(area.Value()));
    app.SetRoot(host.Value());
    const auto frame = [&app]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(PanelTestViewport, {}), 1));
    };
    REQUIRE(frame());
    const ui::Element* header = area.Value()->TabHeader(LogId);
    REQUIRE(header);
    const ui::TextLabel* label = FindLabel(*header);
    REQUIRE(label && label->IsTextBound());
    CHECK(label->GetText() == StringView(PanelNameSource));
    CHECK(panels.DisplayNameAt(0).IsIdentical(MakePanelName()));
    CHECK(panels.DisplayNameAt(1).IsEmpty());

    const CatalogEntry entries[] = {{PanelNameId, PanelNameRevision, PanelNameGerman}};
    provider.Set(MakePanelTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(frame());
    CHECK(area.Value()->TabHeader(LogId) == header);
    CHECK(label->GetText() == StringView(PanelNameGerman));
    CHECK(counters.made == 1);
    app.SetRoot({});
}

// 빈 이름(빈 Text·빈 원문 Invariant)은 등록부와 확장 등록부 모두 거부한다. 확장 등록부는 이름을
// 복제해 등록부에 올린다(확장이 쥔 이름과 같은 Text).
TEST(ShellExtensions_PanelNamesAreTextAndNeverEmpty) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters counters;
    auto unnamed = panels.Register({.id = BrowserId,
                                    .displayName = Text(),
                                    .owner = "Shell",
                                    .makeContent = MakeContent(counters)});
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto blank = panels.Register({.id = BrowserId,
                                  .displayName = Text::FromValue(""),
                                  .owner = "Shell",
                                  .makeContent = MakeContent(counters)});
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument);
    CHECK(panels.Count() == 1 && !panels.IsRegistered(BrowserId));

    ShellExtensions extensions(allocator);
    PanelExtension unnamedExtension = MakeExtension(BrowserId, LogId, counters);
    unnamedExtension.panel.displayName = Text();
    auto unnamedRegistered = extensions.RegisterPanel(Move(unnamedExtension));
    CHECK(!unnamedRegistered && unnamedRegistered.Error() == ErrorCode::InvalidArgument);
    PanelExtension blankExtension = MakeExtension(BrowserId, LogId, counters);
    blankExtension.panel.displayName = Text::FromValue("");
    auto blankRegistered = extensions.RegisterPanel(Move(blankExtension));
    CHECK(!blankRegistered && blankRegistered.Error() == ErrorCode::InvalidArgument);
    auto token = extensions.RegisterPanel(MakeExtension(BrowserId, LogId, counters));
    REQUIRE(token);
    extensions.Attach(panels);
    REQUIRE(panels.Count() == 2 && panels.IdAt(1) == BrowserId);
    const Text expected = TestPanelName;
    CHECK(panels.DisplayNameAt(1).IsIdentical(expected));
    token.Value().Reset();
    extensions.Detach();
}

// 패널 툴팁(RocksStrata 41.3절 3 — Window 메뉴 항목 툴팁)은 확장 등록부가 등록부로 복제해 올린다.
// 주지 않으면 빈 값이고 넘는 번호도 빈 값이다.
TEST(ShellExtensions_PanelToolTipReachesTheRegistry) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters counters;
    ShellExtensions extensions(allocator);
    PanelExtension described = MakeExtension(BrowserId, LogId, counters);
    described.panel.toolTip = PanelToolTipText;
    auto token = extensions.RegisterPanel(Move(described));
    REQUIRE(token);
    extensions.Attach(panels);
    REQUIRE(panels.Count() == 2 && panels.IdAt(1) == BrowserId);
    const Text expected = PanelToolTipText;
    CHECK(panels.ToolTipAt(1).IsIdentical(expected));
    CHECK(panels.ToolTipAt(0).IsEmpty());
    CHECK(panels.ToolTipAt(2).IsEmpty());
    token.Value().Reset();
    extensions.Detach();
}

// 메뉴 자리와 아이콘도 확장 등록부가 등록부로 올린다(RocksStrata 20장 STD463). 자리를 주지 않으면
// Window의 Level Editor 묶음이고, 넘는 번호는 Hidden과 빈 키다.
TEST(ShellExtensions_PanelMenuPlaceReachesTheRegistry) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters counters;
    ShellExtensions extensions(allocator);
    PanelExtension placed = MakeExtension(BrowserId, LogId, counters);
    placed.panel.menu = editor::PanelMenuPlace::Debug;
    placed.panel.icon = editor::panel_icons::Debug;
    auto token = extensions.RegisterPanel(Move(placed));
    REQUIRE(token);
    extensions.Attach(panels);
    REQUIRE(panels.Count() == 2 && panels.IdAt(1) == BrowserId);
    CHECK(panels.MenuPlaceAt(0) == editor::PanelMenuPlace::LevelEditor);
    CHECK(panels.MenuPlaceAt(1) == editor::PanelMenuPlace::Debug);
    CHECK(panels.MenuPlaceAt(2) == editor::PanelMenuPlace::Hidden);
    CHECK(panels.IconAt(1) == editor::panel_icons::Debug);
    CHECK(panels.IconAt(2) == ui::VectorImageKey());
    token.Value().Reset();
    extensions.Detach();
}

// 메뉴의 패널 항목은 자리별로 나뉘고 이름순이다. Inspector 하위 메뉴가 Level Editor 묶음의 맨
// 앞이며(UE FWorkspaceItemSort), Hidden 패널은 어디에도 없다.
TEST(ShellExtensions_PanelMenuEntriesAreGroupedAndSorted) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    Counters counters;
    struct Row {
        StringView id;
        const char* name;
        editor::PanelMenuPlace place;
    };
    const Row rows[] = {{"Viewport", "Viewport 1", editor::PanelMenuPlace::LevelEditor},
                        {"Assets", "Asset Browser", editor::PanelMenuPlace::LevelEditor},
                        {"Inspector2", "Inspector 2", editor::PanelMenuPlace::Inspector},
                        {"Inspector", "Inspector 1", editor::PanelMenuPlace::Inspector},
                        {"Settings", "Editor Preferences", editor::PanelMenuPlace::Hidden},
                        {"Output", "Output Log", editor::PanelMenuPlace::Log}};
    for (const Row& row : rows) {
        REQUIRE(panels.Register({.id = row.id,
                                 .displayName = Text::FromValue(row.name),
                                 .owner = "Shell",
                                 .makeContent = MakeContent(counters),
                                 .menu = row.place}));
    }

    ui::Application app(allocator);
    Allocator* labels = &allocator;
    const SharedPtr<ui::TextShaper> shaper = MakePanelShaper(allocator);
    REQUIRE(shaper);
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator, allocator, app,
        ui::MenuLabelFactory::CreateLambda(
            [labels, shaper](const Text& text, const ui::FontStyle& style) noexcept {
                return ui::MakeStyledLabel(*labels, shaper, text, style);
            }));
    REQUIRE(context);
    const auto shows = [&](editor::PanelMenuPlace place, Span<const StringView> names) noexcept {
        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!editor::AddPanelMenuEntries(builder, panels, place)) {
            return false;
        }

        auto panel = builder.MakePanel();
        if (!panel) {
            return false;
        }

        usize count = 0;
        for (usize index = 0; index < panel.Value()->ChildCount(); ++index) {
            const auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(index));
            if (row == nullptr) {
                continue;
            }

            const ui::TextLabel* label = FindLabel(*row);
            if (label == nullptr || count >= names.Size() || label->GetText() != names[count]) {
                return false;
            }

            ++count;
        }

        return count == names.Size();
    };
    const StringView level[] = {"Inspector", "Asset Browser", PanelNameSource, "Viewport 1"};
    const StringView inspectors[] = {"Inspector 1", "Inspector 2"};
    const StringView logs[] = {"Output Log"};
    CHECK(shows(editor::PanelMenuPlace::LevelEditor, Span<const StringView>(level)));
    CHECK(shows(editor::PanelMenuPlace::Inspector, Span<const StringView>(inspectors)));
    CHECK(shows(editor::PanelMenuPlace::Log, Span<const StringView>(logs)));
    CHECK(shows(editor::PanelMenuPlace::Tools, Span<const StringView>()));
}

namespace {

// 에셋 세부 공장 시험의 기록이다.
struct DetailsLog {
    uint32 made = 0;
    uint32 released = 0;
    uint32 notified = 0;
    // 참이면 빈 element를 돌려준다.
    bool empty = false;
};

class DetailsListener final : public editor::AssetDetailsListener {
public:
    explicit DetailsListener(DetailsLog& log) noexcept : log_(log) {
    }

    void OnAssetDetailsReleasing() noexcept override {
        ++log_.notified;
    }

private:
    DetailsLog& log_;
};

editor::AssetDetailsExtension MakeDetailsExtension(Allocator& allocator, DetailsLog& log) noexcept {
    DetailsLog* target = &log;
    Allocator* memory = &allocator;
    return {.make = editor::AssetDetailsFactory::CreateLambda(
                [target, memory](const editor::AssetDetailsArgs&) noexcept {
                    ++target->made;
                    editor::AssetDetailsContent content;
                    if (!target->empty) {
                        auto frame = SharedPtr<ui::Frame>::TryMake(*memory, *memory);
                        if (!frame) {
                            return Result<editor::AssetDetailsContent>::Failure(frame.Error());
                        }

                        content.element = frame.Value();
                    }

                    content.release =
                        Delegate<void()>::CreateLambda([target]() noexcept { ++target->released; });
                    return Result<editor::AssetDetailsContent>::Success(Move(content));
                }),
            .lease = {}};
}

} // namespace

// 에셋 세부 공장(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 3): 없으면 MakeAssetDetails
// NotFound, 빈 공장 InvalidArgument, 하나만(AlreadyExists). 빈 element는 release를 부르고
// InvalidArgument다. 토큰을 놓으면 알림 쪽을 먼저 부르고 공장이 빠진다.
TEST(ShellExtensions_AssetDetailsFactory) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    DetailsLog log;
    DetailsListener listener(log);
    const editor::AssetDetailsArgs args{};

    CHECK(!extensions.HasAssetDetails());
    auto missing = extensions.MakeAssetDetails(args);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto unbound = extensions.RegisterAssetDetails({});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterAssetDetails(MakeDetailsExtension(allocator, log));
    REQUIRE(token);
    CHECK(extensions.HasAssetDetails());
    auto second = extensions.RegisterAssetDetails(MakeDetailsExtension(allocator, log));
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);

    auto made = extensions.MakeAssetDetails(args);
    REQUIRE(made);
    CHECK(made.Value().element && made.Value().release.IsBound() && log.made == 1);
    made.Value().release.Execute();
    CHECK(log.released == 1);

    log.empty = true;
    auto empty = extensions.MakeAssetDetails(args);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    CHECK(log.made == 2 && log.released == 2);

    extensions.SetAssetDetailsListener(&listener);
    token.Value().Reset();
    CHECK(log.notified == 1 && !extensions.HasAssetDetails());
    auto gone = extensions.MakeAssetDetails(args);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
    extensions.SetAssetDetailsListener(nullptr);
}

// 에셋 선택기 공장(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.13절 4): 없으면 MakeAssetPicker
// NotFound, 빈 공장 InvalidArgument, 하나만(AlreadyExists). 공장은 config를 받고 빈 element는
// InvalidArgument다. 토큰을 놓으면 빠진다. 셸 연결(ShellAssetBrowsing)은 재료가 모자라면 만들지
// 않는다(NotFound).
TEST(ShellExtensions_AssetPickerFactory) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    uint32 made = 0;
    bool empty = false;
    editor::AssetPickerSelectionMode seen = editor::AssetPickerSelectionMode::Multi;
    Allocator* memory = &allocator;
    const auto makeExtension = [memory, &made, &empty, &seen]() noexcept {
        return editor::AssetPickerExtension{
            .make = editor::AssetPickerFactory::CreateLambda(
                [memory, &made, &empty, &seen](const editor::AssetPickerArgs&,
                                               editor::AssetPickerConfig&& config) noexcept {
                    ++made;
                    seen = config.selection;
                    if (empty) {
                        return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>());
                    }

                    auto frame = SharedPtr<ui::Frame>::TryMake(*memory, *memory);
                    if (!frame) {
                        return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
                    }

                    return Result<SharedPtr<ui::Element>>::Success(
                        SharedPtr<ui::Element>(frame.Value()));
                }),
            .lease = {}};
    };

    CHECK(!extensions.HasAssetPicker());
    auto missing = extensions.MakeAssetPicker({}, {});
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto unbound = extensions.RegisterAssetPicker({});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterAssetPicker(makeExtension());
    REQUIRE(token);
    CHECK(extensions.HasAssetPicker());
    auto second = extensions.RegisterAssetPicker(makeExtension());
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);

    auto picker =
        extensions.MakeAssetPicker({}, {.selection = editor::AssetPickerSelectionMode::Single});
    REQUIRE(picker);
    CHECK(picker.Value() && made == 1 && seen == editor::AssetPickerSelectionMode::Single);
    empty = true;
    auto blank = extensions.MakeAssetPicker({}, {});
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument && made == 2);

    // 셸 연결: 재료(세션·셰이퍼)가 없으면 공장이 있어도 만들지 않는다.
    editor::ShellAssetBrowsing browsing(allocator);
    CHECK(!browsing.CanMakeAssetPicker());
    auto unset = browsing.MakeAssetPicker({});
    CHECK(!unset && unset.Error() == ErrorCode::NotFound);
    browsing.SetPickerSource(&extensions, {.allocator = &allocator});
    CHECK(!browsing.CanMakeAssetPicker() && made == 2);

    token.Value().Reset();
    CHECK(!extensions.HasAssetPicker());
    auto gone = extensions.MakeAssetPicker({}, {});
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
}

// 경로 선택기 공장이다(Docs/Design/RocksStrata 38장 세부 5): 없으면 NotFound, 빈 공장
// InvalidArgument, 하나만(AlreadyExists), 설정은 공장으로 옮겨 가고 빈 element는 InvalidArgument다.
// 셸 연결은 재료가 없거나 공장이 없으면 대화상자를 열 수 없다(NotReady). 토큰을 놓으면 빠진다.
TEST(ShellExtensions_PathPicker) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    uint32 made = 0;
    bool empty = false;
    editor::PathPickerMode seen = editor::PathPickerMode::Folder;
    Allocator* memory = &allocator;
    const auto makeExtension = [memory, &made, &empty, &seen]() noexcept {
        return editor::PathPickerExtension{
            .make = editor::PathPickerFactory::CreateLambda(
                [memory, &made, &empty, &seen](const editor::AssetPickerArgs&,
                                               editor::PathPickerConfig&& config) noexcept {
                    ++made;
                    seen = config.mode;
                    if (empty) {
                        return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>());
                    }

                    auto frame = SharedPtr<ui::Frame>::TryMake(*memory, *memory);
                    if (!frame) {
                        return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
                    }

                    return Result<SharedPtr<ui::Element>>::Success(
                        SharedPtr<ui::Element>(frame.Value()));
                }),
            .lease = {}};
    };

    CHECK(!extensions.HasPathPicker());
    auto missing = extensions.MakePathPicker({}, {});
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto unbound = extensions.RegisterPathPicker({});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterPathPicker(makeExtension());
    REQUIRE(token);
    CHECK(extensions.HasPathPicker());
    auto second = extensions.RegisterPathPicker(makeExtension());
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);

    auto picker = extensions.MakePathPicker({}, {.mode = editor::PathPickerMode::AssetName});
    REQUIRE(picker);
    CHECK(picker.Value() && made == 1 && seen == editor::PathPickerMode::AssetName);
    empty = true;
    auto blank = extensions.MakePathPicker({}, {});
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument && made == 2);

    // 셸 연결: 재료(세션·셰이퍼)가 없으면 공장이 있어도 열지 않는다(대화상자 창도 없다).
    editor::ShellAssetBrowsing browsing(allocator);
    CHECK(!browsing.CanOpenPathDialog() && !browsing.IsPathDialogOpen());
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    REQUIRE(frame);
    browsing.SetPickerSource(&extensions, {.allocator = &allocator});
    CHECK(!browsing.CanOpenPathDialog());
    auto unready = browsing.OpenPathDialog(*frame.Value(), {}, {});
    CHECK(!unready && unready.Error() == ErrorCode::NotReady && made == 2);

    token.Value().Reset();
    CHECK(!extensions.HasPathPicker());
    auto gone = extensions.MakePathPicker({}, {});
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
}

// Reference Viewer 열기 연결이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.14절 4·5): 없으면
// ShowReferences NotFound, 빈 함수 InvalidArgument, 하나만(AlreadyExists), 빈 목록
// InvalidArgument(함수를 부르지 않는다), 함수 오류는 그대로다. 셸 연결(ShellAssetBrowsing)은 확장
// 등록부를 받기 전 NotFound이고 받으면 같은 함수로 간다. 토큰을 놓으면 빠진다.
TEST(ShellExtensions_ReferenceViewer) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    uint32 shown = 0;
    usize seen = 0;
    bool refuse = false;
    const auto makeExtension = [&shown, &seen, &refuse]() noexcept {
        return editor::ReferenceViewerExtension{
            .show = editor::ReferenceViewerShow::CreateLambda(
                [&shown, &seen, &refuse](Span<const AssetId> assets) noexcept {
                    ++shown;
                    seen = assets.Size();
                    return refuse ? Result<void>::Failure(ErrorCode::NotReady)
                                  : Result<void>::Success();
                }),
            .lease = {}};
    };

    const AssetId assets[] = {AssetId{Guid{1, 2}}, AssetId{Guid{3, 4}}};
    CHECK(!extensions.HasReferenceViewer());
    auto missing = extensions.ShowReferences(assets);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto unbound = extensions.RegisterReferenceViewer({});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterReferenceViewer(makeExtension());
    REQUIRE(token);
    CHECK(extensions.HasReferenceViewer());
    auto second = extensions.RegisterReferenceViewer(makeExtension());
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);

    CHECK(extensions.ShowReferences(assets).IsOk() && shown == 1 && seen == 2);
    auto empty = extensions.ShowReferences({});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument && shown == 1);
    refuse = true;
    auto refused = extensions.ShowReferences(assets);
    CHECK(!refused && refused.Error() == ErrorCode::NotReady && shown == 2);
    refuse = false;

    // 셸 연결: 확장 등록부를 받기 전에는 없다.
    editor::ShellAssetBrowsing browsing(allocator);
    CHECK(!browsing.CanShowReferences());
    auto unset = browsing.ShowReferences(assets);
    CHECK(!unset && unset.Error() == ErrorCode::NotFound);
    browsing.SetPickerSource(&extensions, {.allocator = &allocator});
    CHECK(browsing.CanShowReferences());
    const AssetId one[] = {assets[0]};
    CHECK(browsing.ShowReferences(one).IsOk() && shown == 3 && seen == 1);

    token.Value().Reset();
    CHECK(!extensions.HasReferenceViewer() && !browsing.CanShowReferences());
    auto gone = extensions.ShowReferences(assets);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound && shown == 3);
}

// 서랍 연결이다(Docs/Design/RocksStrata 20.10절 STD163): drawer.id가 있는 확장은 Attach가 서랍
// 자리에 달고(패널 id와 정보 그대로), 토큰을 놓으면 패널보다 먼저 떼고, Detach도 뗀다. 서랍 자리가
// 거절하면 패널은 남는다. 단추 글자 없는 서랍은 등록 InvalidArgument다.
TEST(ShellExtensions_DrawersFollowExtensions) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;

    struct RecordingDrawers final : editor::PanelDrawerHost {
        Result<void> AddPanelDrawer(StringView panel,
                                    editor::PanelDrawer& drawer) noexcept override {
            ++added;
            lastPanel = panel;
            lastDrawer = drawer.id;
            lastOrder = drawer.order;
            return refuse ? Result<void>::Failure(ErrorCode::AlreadyExists)
                          : Result<void>::Success();
        }

        void RemovePanelDrawer(StringView drawer) noexcept override {
            ++removed;
            lastRemoved = drawer;
        }

        uint32 added = 0;
        uint32 removed = 0;
        bool refuse = false;
        StringView lastPanel{};
        StringView lastDrawer{};
        StringView lastRemoved{};
        int32 lastOrder = 0;
    };

    RecordingDrawers drawers;
    Counters browser;
    Counters lone;
    ShellExtensions extensions(allocator);

    PanelExtension noText = MakeExtension(LoneId, {}, lone);
    noText.drawer.id = "LoneDrawer";
    CHECK(extensions.RegisterPanel(Move(noText)).Error() == ErrorCode::InvalidArgument);

    PanelExtension withDrawer = MakeExtension(BrowserId, LogId, browser);
    withDrawer.openOnRegister = false;
    withDrawer.drawer.id = "BrowserDrawer";
    withDrawer.drawer.buttonText = Text::FromValue("Browser");
    withDrawer.drawer.order = editor::PanelDrawerOrderContent;
    auto token = extensions.RegisterPanel(Move(withDrawer));
    REQUIRE(token);
    CHECK(drawers.added == 0);

    extensions.Attach(panels, &drawers);
    CHECK(drawers.added == 1 && drawers.lastPanel == BrowserId &&
          drawers.lastDrawer == "BrowserDrawer" &&
          drawers.lastOrder == editor::PanelDrawerOrderContent);
    CHECK(panels.IsRegistered(BrowserId) && browser.made == 0);

    // 토큰을 놓으면 서랍을 떼고 패널을 뺀다.
    token.Value().Reset();
    CHECK(drawers.removed == 1 && drawers.lastRemoved == "BrowserDrawer");
    CHECK(!panels.IsRegistered(BrowserId));

    // 서랍 없는 확장은 서랍 자리를 부르지 않는다. 거절된 서랍은 패널만 남고 떼지 않는다.
    auto plain = extensions.RegisterPanel(MakeExtension(LoneId, {}, lone));
    REQUIRE(plain);
    CHECK(drawers.added == 1);
    drawers.refuse = true;
    PanelExtension refused = MakeExtension(BrowserId, LogId, browser);
    refused.openOnRegister = false;
    refused.drawer.id = "BrowserDrawer";
    refused.drawer.buttonText = Text::FromValue("Browser");
    auto refusedToken = extensions.RegisterPanel(Move(refused));
    REQUIRE(refusedToken);
    CHECK(drawers.added == 2 && panels.IsRegistered(BrowserId));
    refusedToken.Value().Reset();
    CHECK(drawers.removed == 1);

    // 실행 중 등록한 서랍은 Detach가 뗀다.
    drawers.refuse = false;
    PanelExtension late = MakeExtension(BrowserId, LogId, browser);
    late.openOnRegister = false;
    late.drawer.id = "BrowserDrawer";
    late.drawer.buttonText = Text::FromValue("Browser");
    auto lateToken = extensions.RegisterPanel(Move(late));
    REQUIRE(lateToken);
    CHECK(drawers.added == 3);
    extensions.Detach();
    CHECK(drawers.removed == 2);
    lateToken.Value().Reset();
    plain.Value().Reset();
    CHECK(drawers.removed == 2);
}

namespace {

// 서랍 자리 하나다(단 서랍 id를 남긴다 — 자리 목록 시험).
struct DrawerHostProbe final : editor::PanelDrawerHost {
    explicit DrawerHostProbe(Allocator& allocator) noexcept : drawers(allocator) {
    }

    Result<void> AddPanelDrawer(StringView, editor::PanelDrawer& drawer) noexcept override {
        return drawers.TryPushBack(drawer.id);
    }

    void RemovePanelDrawer(StringView drawer) noexcept override {
        for (usize at = 0; at < drawers.Size(); ++at) {
            if (drawers[at] == drawer) {
                (void)drawers.TryRemoveAt(at);
                return;
            }
        }
    }

    Array<StringView> drawers;
};

} // namespace

// 서랍 자리 목록이다(Docs/Design/MaterialEditor 5.7절 ME1b3a 세부 1): Attach의 주 창 자리와 더한
// 자리 모두에 확장 서랍이 달리고, 뒤에 더한 자리도 올라간 확장 서랍을 받는다. 같은 자리 두 번은
// AlreadyExists, 자리를 떼면 그 자리만 빠지고, 확장을 풀면 모든 자리에서 빠진다. Detach는 모든
// 자리에서 떼고 목록을 비운다(그 뒤 DetachDrawerHost는 아무것도 하지 않는다).
TEST(ShellExtensions_DrawerHosts) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    DrawerHostProbe main(allocator);
    DrawerHostProbe window(allocator);
    DrawerHostProbe late(allocator);
    Counters browser;
    ShellExtensions extensions(allocator);

    // 올라가기 전에 붙인 자리도 Publish가 채운다.
    REQUIRE(extensions.AttachDrawerHost(window));
    CHECK(extensions.AttachDrawerHost(window).Error() == ErrorCode::AlreadyExists);
    PanelExtension withDrawer = MakeExtension(BrowserId, LogId, browser);
    withDrawer.openOnRegister = false;
    withDrawer.drawer.id = "BrowserDrawer";
    withDrawer.drawer.buttonText = Text::FromValue("Browser");
    auto token = extensions.RegisterPanel(Move(withDrawer));
    REQUIRE(token);
    CHECK(window.drawers.IsEmpty());
    extensions.Attach(panels, &main);
    CHECK(main.drawers.Size() == 1 && window.drawers.Size() == 1);
    // 주 창 자리는 먼저 붙은 자리보다 앞이다.
    CHECK(extensions.DrawerHostCount() == 2 && extensions.DrawerHostAt(0) == &main &&
          extensions.DrawerHostAt(1) == &window);

    // 뒤에 더한 자리도 받는다. 자리를 떼면 그 자리만 빠진다.
    REQUIRE(extensions.AttachDrawerHost(late));
    REQUIRE(late.drawers.Size() == 1);
    CHECK(late.drawers[0] == "BrowserDrawer");
    extensions.DetachDrawerHost(late);
    CHECK(late.drawers.IsEmpty() && main.drawers.Size() == 1 && window.drawers.Size() == 1);
    extensions.DetachDrawerHost(late);
    CHECK(late.drawers.IsEmpty());

    // 확장을 풀면 모든 자리에서 빠진다.
    token.Value().Reset();
    CHECK(main.drawers.IsEmpty() && window.drawers.IsEmpty());

    // Detach는 모든 자리에서 떼고 목록을 비운다.
    PanelExtension again = MakeExtension(BrowserId, LogId, browser);
    again.openOnRegister = false;
    again.drawer.id = "BrowserDrawer";
    again.drawer.buttonText = Text::FromValue("Browser");
    auto againToken = extensions.RegisterPanel(Move(again));
    REQUIRE(againToken);
    CHECK(main.drawers.Size() == 1 && window.drawers.Size() == 1);
    extensions.Detach();
    CHECK(main.drawers.IsEmpty() && window.drawers.IsEmpty());
    CHECK(extensions.DrawerHostCount() == 0);
    extensions.DetachDrawerHost(window);
    REQUIRE(extensions.AttachDrawerHost(window));
    extensions.DetachDrawerHost(window);
    againToken.Value().Reset();
}

namespace {

// 떠 있는 창 대역이다(창 하나에 패널 하나 — 20.12절 STD167 시험).
class FakePanelWindows final : public editor::PanelWindowHost {
public:
    explicit FakePanelWindows(Allocator& allocator) noexcept : inWindow(allocator) {
    }

    Result<bool> RevealInWindow(StringView id) noexcept override {
        ++reveals;
        return Result<bool>::Success(!inWindow.IsEmpty() && inWindow.View() == id);
    }

    Result<void> OpenInNewWindow(StringView id, Vec2 size) noexcept override {
        ++newWindows;
        lastSize = size;
        return inWindow.TryAssign(id);
    }

    bool IsOpenInWindow(StringView id) const noexcept override {
        return !inWindow.IsEmpty() && inWindow.View() == id;
    }

    Result<bool> CloseInWindow(StringView id) noexcept override {
        ++closes;
        if (!IsOpenInWindow(id)) {
            return Result<bool>::Success(false);
        }

        inWindow.Clear();
        return Result<bool>::Success(true);
    }

    Result<bool> DrawAttention(StringView id) noexcept override {
        ++attentions;
        return Result<bool>::Success(IsOpenInWindow(id));
    }

    String inWindow;
    Vec2 lastSize{};
    uint32 reveals = 0;
    uint32 newWindows = 0;
    uint32 closes = 0;
    uint32 attentions = 0;
};

constexpr StringView PrefsId = "Prefs";
constexpr StringView SmallId = "Small";
constexpr Vec2 SmallWindowSize{300, 200};

} // namespace

// 등록부 열기 순서다(Docs/Design/RocksStrata 20.12절 STD167 — UE InvokeTab): 열린 탭 앞으로 → 떠
// 있는 창의 탭 앞으로 → 닫힌 자리 → 새 창(windowSize). 창 자리가 없으면 첫 묶음이다. IsOpen·Close·
// Unregister·CloseOwner는 떠 있는 창도 본다. 열지 않는 확장의 placement는 닫힌 자리가 된다.
TEST(ShellExtensions_PanelOpenFollowsTheUnrealOrder) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    Counters prefs;
    Counters small;
    Counters browser;
    REQUIRE(panels.Register(
        {.id = PrefsId, .displayName = TestPanelName, .makeContent = MakeContent(prefs)}));
    REQUIRE(panels.Register({.id = SmallId,
                             .displayName = TestPanelName,
                             .owner = "TestModule",
                             .makeContent = MakeContent(small),
                             .windowSize = SmallWindowSize}));
    CHECK(panels.Register({.id = "EditorSized",
                           .displayName = TestPanelName,
                           .makeContent = MakeContent(small),
                           .windowSize = editor::PanelEditorWindowSize}));
    CHECK(panels
              .Register({.id = "Zero",
                         .displayName = TestPanelName,
                         .makeContent = MakeContent(small),
                         .windowSize = {0, 10}})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(panels.SetClosedPlace("Missing", LogId, ui::DockSide::Bottom).Error() ==
          ErrorCode::NotFound);

    // 열지 않는 확장의 placement는 닫힌 자리다(UE 배치의 ClosedTab).
    ShellExtensions extensions(allocator);
    PanelExtension closed = MakeExtension(BrowserId, LogId, browser);
    closed.placement.side = ui::DockSide::Bottom;
    closed.placement.share = 0.35f;
    closed.openOnRegister = false;
    auto token = extensions.RegisterPanel(Move(closed));
    REQUIRE(token);
    extensions.Attach(panels);
    CHECK(area.CanRestoreTab(BrowserId) && !panels.IsOpen(BrowserId));

    FakePanelWindows windows(allocator);
    panels.SetWindowHost(&windows);
    // 열린 탭은 앞으로만(창 자리를 부르지 않는다).
    REQUIRE(panels.Open(LogId));
    CHECK(windows.reveals == 0 && windows.newWindows == 0);
    // 주의를 끌며 열면 열린 뒤 그 창과 탭을 창 자리에 맡긴다.
    REQUIRE(panels.OpenWithAttention(LogId));
    CHECK(windows.attentions == 1 && windows.newWindows == 0);
    CHECK(panels.OpenWithAttention("Missing").Error() == ErrorCode::NotFound);
    CHECK(windows.attentions == 1);
    // 닫힌 자리가 있으면 그 자리다.
    REQUIRE(panels.Open(BrowserId));
    CHECK(area.IsOpen(BrowserId) && area.IsActive(LogId) && windows.newWindows == 0);
    // 자리가 없으면 새 창이고, 크기는 windowSize다(기본 1000×600).
    REQUIRE(panels.Open(PrefsId));
    CHECK(windows.newWindows == 1 && windows.inWindow.View() == PrefsId);
    CHECK(windows.lastSize.x == editor::PanelDefaultWindowSize.x &&
          windows.lastSize.y == editor::PanelDefaultWindowSize.y);
    CHECK(!area.IsOpen(PrefsId) && panels.IsOpen(PrefsId));
    // 다시 열면 창을 앞으로 낼 뿐이다.
    REQUIRE(panels.Open(PrefsId));
    CHECK(windows.newWindows == 1);
    REQUIRE(panels.Close(PrefsId));
    CHECK(!panels.IsOpen(PrefsId) && windows.closes == 1);
    // 닫을 것이 없으면 NotFound다(창 자리에도 묻는다).
    CHECK(panels.Close(PrefsId).Error() == ErrorCode::NotFound);
    REQUIRE(panels.Open(SmallId));
    CHECK(windows.newWindows == 2 && windows.lastSize.x == SmallWindowSize.x &&
          windows.lastSize.y == SmallWindowSize.y);
    // 모듈 내리기(CloseOwner)는 떠 있는 창의 패널도 닫는다.
    panels.CloseOwner("TestModule");
    CHECK(!panels.IsOpen(SmallId) && windows.closes == 3);
    // Unregister도 떠 있는 창의 패널을 닫는다.
    REQUIRE(panels.Open(PrefsId));
    REQUIRE(panels.Unregister(PrefsId));
    CHECK(windows.inWindow.IsEmpty() && windows.closes == 4);

    // 창 자리가 없으면 자리 없는 패널은 첫 묶음에 열린다.
    panels.SetWindowHost(nullptr);
    REQUIRE(panels.Open(SmallId));
    CHECK(area.IsOpen(SmallId) && windows.newWindows == 3);
    token.Value().Reset();
    extensions.Detach();
}

// 확장이 정한 창 크기도 등록부에 간다(배치 없는 확장은 새 창에 열린다).
TEST(ShellExtensions_PanelWindowSizeReachesTheRegistry) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    FakePanelWindows windows(allocator);
    scene.panels->SetWindowHost(&windows);
    Counters counters;
    ShellExtensions extensions(allocator);
    PanelExtension sized = MakeExtension(SmallId, {}, counters);
    sized.panel.windowSize = SmallWindowSize;
    sized.openOnRegister = false;
    auto token = extensions.RegisterPanel(Move(sized));
    REQUIRE(token);
    extensions.Attach(*scene.panels);
    REQUIRE(extensions.OpenPanel(SmallId));
    CHECK(windows.newWindows == 1 && windows.lastSize.x == SmallWindowSize.x &&
          windows.lastSize.y == SmallWindowSize.y);
    token.Value().Reset();
    extensions.Detach();
    scene.panels->SetWindowHost(nullptr);
}

// 열지 않는 확장의 가장자리 배치도 닫힌 자리다(20.12절 STD168 — AI Agent 패널). 자리가 될 수 없는
// 배치만 새 창에 열린다.
TEST(ShellExtensions_ClosedEdgePanelOpensAtTheEdge) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    CHECK(panels.SetClosedEdge("Missing", ui::DockSide::Right).Error() == ErrorCode::NotFound);

    Counters counters;
    ShellExtensions extensions(allocator);
    PanelExtension edge = MakeExtension(BrowserId, {}, counters);
    edge.placement = {.side = ui::DockSide::Right, .share = 0.3f, .edge = true};
    edge.openOnRegister = false;
    PanelExtension broken = MakeExtension(ClosedId, {}, counters);
    broken.placement = {.edge = true};
    broken.openOnRegister = false;
    PanelExtension sideOnly = MakeExtension(LoneId, {}, counters);
    sideOnly.placement = {.side = ui::DockSide::Right};
    sideOnly.openOnRegister = false;
    auto edgeToken = extensions.RegisterPanel(Move(edge));
    auto brokenToken = extensions.RegisterPanel(Move(broken));
    auto sideToken = extensions.RegisterPanel(Move(sideOnly));
    REQUIRE(edgeToken && brokenToken && sideToken);
    FakePanelWindows windows(allocator);
    panels.SetWindowHost(&windows);
    extensions.Attach(panels);
    CHECK(!panels.IsOpen(BrowserId));

    REQUIRE(extensions.OpenPanel(BrowserId));
    CHECK(area.IsOpen(BrowserId) && area.IsActive(LogId) && windows.newWindows == 0);
    REQUIRE(extensions.OpenPanel(ClosedId));
    CHECK(windows.newWindows == 1 && !area.IsOpen(ClosedId));
    REQUIRE(extensions.OpenPanel(LoneId));
    CHECK(windows.newWindows == 2 && !area.IsOpen(LoneId));

    panels.SetWindowHost(nullptr);
    edgeToken.Value().Reset();
    brokenToken.Value().Reset();
    sideToken.Value().Reset();
    extensions.Detach();
}

// 내용이 바뀌는 패널의 탭 이름과 되살아나지 않는 패널이다(Docs/Design/RocksStrata/
// 51-EditorModes.ko.md 51.7절).
TEST(ShellExtensions_PanelTitleAndTransient) {
    SystemAllocator allocator;
    ShellScene scene(allocator);
    REQUIRE(scene.Start(allocator));
    PanelRegistry& panels = *scene.panels;
    ui::DockManager& area = scene.Area();
    Counters counters;
    ShellExtensions extensions(allocator);
    CHECK(extensions.SetPanelTitle(ClosedId, Text()).Error() == ErrorCode::NotReady);
    CHECK(extensions.Services() == nullptr);
    extensions.CloseTransientPanels();

    PanelExtension closed = MakeExtension(ClosedId, LogId, counters);
    closed.placement.side = ui::DockSide::Left;
    closed.openOnRegister = false;
    closed.transient = true;
    auto token = extensions.RegisterPanel(Move(closed));
    auto kept = extensions.RegisterPanel(MakeExtension(BrowserId, LogId, counters));
    REQUIRE(token && kept);
    extensions.Attach(panels);
    CHECK(!panels.IsOpen(ClosedId));
    CHECK(extensions.Services() == &panels.Services());
    CHECK(extensions.SetPanelTitle("Missing", Text()).Error() == ErrorCode::NotFound);

    // 닫힌 동안 정한 이름도 열 때 보인다. 등록한 이름은 그대로다.
    constexpr TextLiteral ModeTitle = Loc("ShellExtensionsTests.Panel.Mode", "Terrain");
    REQUIRE(extensions.SetPanelTitle(ClosedId, Text(ModeTitle)));
    REQUIRE(extensions.OpenPanel(ClosedId));
    const auto shown = [&area]() noexcept {
        const ui::Element* header = area.TabHeader(ClosedId);
        const ui::TextLabel* label = header != nullptr ? FindLabel(*header) : nullptr;
        return label != nullptr ? label->GetText() : StringView();
    };
    CHECK(shown() == "Terrain");
    CHECK(panels.DisplayNameAt(1).IsIdentical(Text(TestPanelName)));

    // 열린 탭은 바로 바뀌고, 빈 이름이면 등록한 이름이다.
    constexpr TextLiteral OtherTitle = Loc("ShellExtensionsTests.Panel.OtherMode", "Foliage");
    REQUIRE(extensions.SetPanelTitle(ClosedId, Text(OtherTitle)));
    CHECK(shown() == "Foliage");
    REQUIRE(extensions.SetPanelTitle(ClosedId, Text()));
    CHECK(shown() == "Test Panel");

    // transient 패널만 닫히고, 다시 열면 정한 자리에 열린다.
    extensions.CloseTransientPanels();
    CHECK(!panels.IsOpen(ClosedId));
    CHECK(panels.IsOpen(BrowserId));
    CHECK(area.CanRestoreTab(ClosedId));
    REQUIRE(extensions.OpenPanel(ClosedId));
    CHECK(area.IsOpen(ClosedId));

    token.Value().Reset();
    kept.Value().Reset();
    // 끝나기 직전 알림에서는 셸 재료가 아직 있다.
    bool live = false;
    bool* seen = &live;
    const ShellExtensions* shell = &extensions;
    REQUIRE(extensions.OnDetaching().TryAdd(Delegate<void()>::CreateLambda(
        [seen, shell]() noexcept { *seen = shell->Services() != nullptr; })));
    extensions.Detach();
    CHECK(live);
    CHECK(extensions.Services() == nullptr);
}

// 주 창 명령 목록이다(51장 51.6절): 붙기 전에 더한 것은 붙을 때, 뒤에 더한 것은 바로 듣고, 토큰을
// 놓거나 Detach하면 듣지 않는다.
TEST(ShellExtensions_WindowCommands) {
    SystemAllocator allocator;
    constexpr Guid EarlyCommand{0x5748454C4C54ull, 1};
    constexpr Guid LateCommand{0x5748454C4C54ull, 2};
    ui::CommandSet set(allocator);
    const TextLiteral name = Loc("ShellExtensionsTests.Command", "Command");
    REQUIRE(set.Add(EarlyCommand, Text(name), Text(name),
                    {.primary = {.key = input::Key::Digit1, .shift = true}, .secondary = {}},
                    Text(name)));
    REQUIRE(set.Add(LateCommand, Text(name), Text(name),
                    {.primary = {.key = input::Key::Digit2, .shift = true}, .secondary = {}},
                    Text(name)));
    ui::BindingManager bindings(allocator);
    REQUIRE(bindings.Register(set));
    int32 early = 0;
    int32 late = 0;
    const auto makeList = [&](Guid id, int32& count) noexcept {
        auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, set, bindings);
        int32* target = &count;
        if (list) {
            (void)list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(
                                             [target]() noexcept { ++*target; })});
        }

        return list ? list.Value() : SharedPtr<ui::CommandList>();
    };
    const SharedPtr<ui::CommandList> earlyList = makeList(EarlyCommand, early);
    const SharedPtr<ui::CommandList> lateList = makeList(LateCommand, late);
    REQUIRE(earlyList && lateList);

    ui::Application app(allocator);
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    const auto press = [&app](input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    };

    ShellExtensions extensions(allocator);
    CHECK(extensions.RegisterWindowCommands({}, {}).Error() == ErrorCode::InvalidArgument);
    auto first = extensions.RegisterWindowCommands(earlyList, {});
    REQUIRE(first);
    CHECK(extensions.RegisterWindowCommands(earlyList, {}).Error() == ErrorCode::AlreadyExists);
    press(input::Key::Digit1);
    CHECK(early == 0);

    extensions.AttachWindowCommands(app);
    press(input::Key::Digit1);
    CHECK(early == 1);
    auto second = extensions.RegisterWindowCommands(lateList, {});
    REQUIRE(second);
    press(input::Key::Digit2);
    CHECK(late == 1);

    // 범위를 주고 다시 걸면 그 요소가 보일 때만 듣는다(RocksStrata 43.4.4절 STD394). 나중에 더한
    // 목록도 같다.
    second.Value().Reset();
    extensions.Detach();
    auto scope = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(scope);
    REQUIRE(root.Value()->TryAddChild(scope.Value()));
    extensions.AttachWindowCommands(app, scope.Value());
    second = extensions.RegisterWindowCommands(lateList, {});
    REQUIRE(second);
    scope.Value()->SetVisibility(ui::Visibility::Collapsed);
    press(input::Key::Digit1);
    press(input::Key::Digit2);
    CHECK(early == 1);
    CHECK(late == 1);
    scope.Value()->SetVisibility(ui::Visibility::Visible);
    press(input::Key::Digit1);
    press(input::Key::Digit2);
    CHECK(early == 2);
    CHECK(late == 2);

    first.Value().Reset();
    press(input::Key::Digit1);
    CHECK(early == 2);
    extensions.Detach();
    press(input::Key::Digit2);
    CHECK(late == 2);
    second.Value().Reset();
    app.SetRoot({});
}

// 저장 전 hook 확장(Docs/Design/MaterialEditor 5.4절): 등록하면 AssetPreSave() 테이블에 들고, 빈
// 타입·hook 없음 InvalidArgument, 같은 타입 AlreadyExists다. 토큰을 놓으면 표에서 빠진다.
TEST(ShellExtensions_AssetPreSaveHooks) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    const TypeId type{Guid{7, 9}};
    const auto hook = []() noexcept {
        return editor::AssetPreSaveHook::CreateLambda(
            [](const editor::AssetPreSaveArgs&) noexcept { return Result<void>::Success(); });
    };
    CHECK(extensions.AssetPreSave().Count() == 0);
    auto untyped = extensions.RegisterAssetPreSave({.type = {}, .hook = hook(), .lease = {}});
    CHECK(!untyped && untyped.Error() == ErrorCode::InvalidArgument);
    auto unbound = extensions.RegisterAssetPreSave({.type = type, .hook = {}, .lease = {}});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);
    auto token = extensions.RegisterAssetPreSave({.type = type, .hook = hook(), .lease = {}});
    REQUIRE(token);
    CHECK(extensions.AssetPreSave().Find(type) != nullptr);
    auto second = extensions.RegisterAssetPreSave({.type = type, .hook = hook(), .lease = {}});
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.AssetPreSave().Count() == 1);
    token.Value().Reset();
    CHECK(extensions.AssetPreSave().Count() == 0 &&
          extensions.AssetPreSave().Find(type) == nullptr);
    auto again = extensions.RegisterAssetPreSave({.type = type, .hook = hook(), .lease = {}});
    CHECK(again && extensions.AssetPreSave().Count() == 1);
}

namespace {

// 프레임 확장 하나의 부름을 순서대로 적는다.
struct FrameLog {
    explicit FrameLog(Allocator& allocator) noexcept : calls(allocator) {
    }

    String calls;
    bool needs = false;
};

editor::ShellFrameExtension MakeFrameExtension(FrameLog& log, StringView name) noexcept {
    FrameLog* out = &log;
    return {.owner = name,
            .update = Delegate<void()>::CreateLambda([out, name]() noexcept {
                REQUIRE(out->calls.TryAppend(name));
                REQUIRE(out->calls.TryAppend("u "));
            }),
            .needsFrames = Delegate<bool()>::CreateLambda([out]() noexcept { return out->needs; }),
            .detach = Delegate<void()>::CreateLambda([out, name]() noexcept {
                REQUIRE(out->calls.TryAppend(name));
                REQUIRE(out->calls.TryAppend("d "));
            }),
            .lease = {}};
}

} // namespace

// 프레임 확장(Docs/Design/AudioSystem 3.60.5절): 붙어 있는 동안만 등록 순서로 부르고, 떨어질 때
// detach를 등록 역순으로 한 번 부른다. 붙은 채 토큰을 놓으면 그 확장의 detach가 먼저 온다. 떨어진
// 뒤에 놓으면 다시 부르지 않는다.
TEST(ShellExtensions_FrameExtensions) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    FrameLog log(allocator);
    auto unnamed = extensions.RegisterFrameExtension(MakeFrameExtension(log, {}));
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto idle = extensions.RegisterFrameExtension({.owner = "Idle"});
    CHECK(!idle && idle.Error() == ErrorCode::InvalidArgument);

    auto first = extensions.RegisterFrameExtension(MakeFrameExtension(log, "A"));
    auto second = extensions.RegisterFrameExtension(MakeFrameExtension(log, "B"));
    REQUIRE(first && second);
    log.needs = true;
    extensions.TickFrameExtensions();
    CHECK(log.calls.IsEmpty() && !extensions.FrameExtensionsNeedFrames());

    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    const SharedPtr<ui::TextShaper> shaper = MakePanelShaper(allocator);
    REQUIRE(area && shaper);
    PanelRegistry panels(allocator, *area.Value(), MakeLabels(allocator, shaper));
    extensions.Attach(panels);
    extensions.TickFrameExtensions();
    CHECK(log.calls.View() == "Au Bu " && extensions.FrameExtensionsNeedFrames());
    log.needs = false;
    CHECK(!extensions.FrameExtensionsNeedFrames());

    log.calls.Clear();
    extensions.Detach();
    extensions.Detach();
    extensions.TickFrameExtensions();
    CHECK(log.calls.View() == "Bd Ad ");

    // 다시 붙으면 다시 돈다. 붙은 채 놓으면 detach가 온다.
    log.calls.Clear();
    extensions.Attach(panels);
    first.Value().Reset();
    extensions.TickFrameExtensions();
    CHECK(log.calls.View() == "Ad Bu ");
    extensions.Detach();
    log.calls.Clear();
    second.Value().Reset();
    CHECK(log.calls.IsEmpty());
}

namespace {

// 세션을 끝내 달라는 부름을 세는 Tryout이다. ends가 거짓이면 프레임 안인 척한다.
struct TryoutHostProbe final : editor::ShellTryoutHost {
    Result<void> RunInSession(const Delegate<void(Engine&)>&) noexcept override {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> RunInEverySession(
        const Delegate<void(Engine&, const editor::ShellTryoutSession&)>&) noexcept override {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    bool EndSessionOf(uint64 extension) noexcept override {
        ++calls;
        last = extension;
        return ends;
    }

    uint32 calls = 0;
    uint64 last = 0;
    bool ends = true;
};

} // namespace

// Tryout 확장(Docs/Design/AudioSystem 3.60c.3절): 할 일이 있어야 하고 같은 Subsystem은 하나다.
// 놓으면 셸의 Tryout에 세션을 끝내게 한 뒤 목록에서 빠진다.
TEST(ShellExtensions_TryoutExtensions) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    const auto listener = []() noexcept {
        return Delegate<void(Engine&)>::CreateLambda([](Engine&) noexcept {});
    };
    auto unnamed = extensions.RegisterTryoutExtension({.started = listener()});
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto idle = extensions.RegisterTryoutExtension({.owner = "Idle"});
    CHECK(!idle && idle.Error() == ErrorCode::InvalidArgument);

    static int key = 0;
    EngineSubsystemType type;
    type.key = &key;
    type.name = "Probe";
    auto first = extensions.RegisterTryoutExtension({.owner = "A", .subsystem = type});
    REQUIRE(first);
    auto again = extensions.RegisterTryoutExtension({.owner = "B", .subsystem = type});
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    // Subsystem이 없는 확장은 여럿이어도 된다.
    auto second = extensions.RegisterTryoutExtension({.owner = "B", .started = listener()});
    auto third = extensions.RegisterTryoutExtension({.owner = "C", .ending = listener()});
    REQUIRE(second && third);
    REQUIRE(extensions.TryoutExtensionCount() == 3);
    const uint64 handle = extensions.TryoutExtensionHandleAt(0);
    REQUIRE(extensions.FindTryoutExtension(handle));
    CHECK(extensions.FindTryoutExtension(handle)->owner == "A");

    // 셸에 Tryout이 없으면 바로 놓는다.
    second.Value().Reset();
    CHECK(extensions.TryoutExtensionCount() == 2);
    TryoutHostProbe host;
    extensions.AttachTryout(&host);
    CHECK(extensions.Tryout() == &host);
    first.Value().Reset();
    CHECK(host.calls == 1 && host.last == handle && !extensions.FindTryoutExtension(handle));
    host.ends = false;
    third.Value().Reset();
    CHECK(host.calls == 2 && extensions.TryoutExtensionCount() == 0);
    extensions.AttachTryout(nullptr);
}

// 화면에서 고른 문구(Docs/Design/Localization 7.10절 "LZ18c 구현 규칙"): 하나만 등록하고, 토큰을
// 놓으면 부르지 않고 다시 등록할 수 있다.
TEST(ShellExtensions_TextPicker) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    uint32 picked = 0;
    const auto makeExtension = [&picked]() noexcept {
        return editor::TextPickerExtension{
            .owner = "Probe",
            .pick = Delegate<void(const editor::TextPick&)>::CreateLambda(
                [&picked](const editor::TextPick&) noexcept { ++picked; })};
    };
    const Text text = Loc("ShellExtensionsTest.Picked", "Picked");
    const TextContextSnapshot source = TextContextSnapshot::Source();
    CHECK(!extensions.HasTextPicker());
    extensions.PickText({.text = text, .context = source});
    auto unbound = extensions.RegisterTextPicker({.owner = "Probe"});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);
    auto unnamed = makeExtension();
    unnamed.owner = {};
    auto refused = extensions.RegisterTextPicker(Move(unnamed));
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterTextPicker(makeExtension());
    REQUIRE(token);
    auto second = extensions.RegisterTextPicker(makeExtension());
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.HasTextPicker());
    extensions.PickText({.text = text, .context = source});
    CHECK(picked == 1);

    token.Value().Reset();
    CHECK(!extensions.HasTextPicker());
    extensions.PickText({.text = text, .context = source});
    CHECK(picked == 1);
    CHECK(extensions.RegisterTextPicker(makeExtension()));
}

TEST(ShellExtensions_ActiveViewport) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    const ui::UiTextureId target{.index = 3, .generation = 1};
    const auto makeExtension = [&target]() noexcept {
        return editor::ActiveViewportExtension{
            .owner = "Probe",
            .renderTarget =
                Delegate<ui::UiTextureId()>::CreateLambda([&target]() noexcept { return target; }),
            .shownCamera =
                Delegate<Optional<editor::SceneViewCamera>()>::CreateLambda([]() noexcept {
                    editor::SceneViewCamera camera;
                    camera.fovDegrees = 60.0;
                    return Optional<editor::SceneViewCamera>(camera);
                })};
    };
    CHECK(extensions.ActiveViewportTarget() == ui::NoUiTexture);
    auto unbound = extensions.RegisterActiveViewport({.owner = "Probe"});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);
    auto unnamed = makeExtension();
    unnamed.owner = {};
    auto refused = extensions.RegisterActiveViewport(Move(unnamed));
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);

    auto token = extensions.RegisterActiveViewport(makeExtension());
    REQUIRE(token);
    auto second = extensions.RegisterActiveViewport(makeExtension());
    CHECK(!second && second.Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.ActiveViewportTarget() == target);
    const Optional<editor::SceneViewCamera> camera = extensions.ActiveViewportShownCamera();
    CHECK(camera.HasValue() && camera.Value().fovDegrees == 60.0);
    // 카메라는 없어도 된다.
    render::ViewDesc view;
    CHECK(!extensions.ReadActiveViewportCamera(view));
    token.Value().Reset();
    CHECK(extensions.ActiveViewportTarget() == ui::NoUiTexture);
    CHECK(!extensions.ActiveViewportShownCamera().HasValue());

    bool isOpen = false;
    auto withCamera = makeExtension();
    withCamera.camera =
        Delegate<bool(render::ViewDesc&)>::CreateLambda([&isOpen](render::ViewDesc& out) noexcept {
            out.nearPlane = isOpen ? 3.0 : out.nearPlane;
            return isOpen;
        });
    token = extensions.RegisterActiveViewport(Move(withCamera));
    REQUIRE(token);
    const double nearPlane = view.nearPlane;
    CHECK((!extensions.ReadActiveViewportCamera(view) && view.nearPlane == nearPlane));
    isOpen = true;
    CHECK((extensions.ReadActiveViewportCamera(view) && view.nearPlane == 3.0));
    token.Value().Reset();
    CHECK(!extensions.ReadActiveViewportCamera(view));
}

} // namespace shell_extensions_tests_file
