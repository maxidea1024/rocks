#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiSampleContent/UiSampleContentCommandlet.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidget.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidgetSlot.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>

// ui-sample-content 명령 시험이다(Docs/Design/UiToolkit/51-Ut5Completion.ko.md 51.5절 "Sandbox
// HUD"): 새 프로젝트에 HUD 패키지를 쓰고 `<경로> <AssetId>` 줄을 낸다. 다시 열면 트리(Widget
// 종류·이름· slot 배치·틀 색·진행 값·채움 색)가 메모리에서 BuildSandboxHud로 지은 것과 같다. 같은
// 경로에 다시 부르면 DuplicatePath 1, --replace면 같은 id로 다시 쓴다. 사용법 위반은 2와
// 사용법이다.
using namespace rocks;
namespace ui_sample_content_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::ui;

namespace {

// HUD Widget 이름이다(SandboxHud.h 설명 순서).
constexpr StringView HudCanvasName = "Hud";
constexpr StringView HudBorderNames[] = {"HealthFrame", "EnergyFrame", "CrosshairHorizontal",
                                         "CrosshairVertical"};
constexpr StringView HudBarNames[] = {"HealthBar", "EnergyBar"};
// 틀·조준선 Border 수와 막대 수다(막대 i는 틀 i 안).
constexpr usize HudBorderCount = sizeof(HudBorderNames) / sizeof(HudBorderNames[0]);
constexpr usize HudBarCount = sizeof(HudBarNames) / sizeof(HudBarNames[0]);
// HUD Widget 수다(canvas 하나, 틀 둘, 막대 둘, 조준선 둘).
constexpr usize HudWidgetCount = 7;
// 기준 트리 Registry 문맥이다.
constexpr ContextId HudReferenceContext{0x5553433154535431ull, 1};

struct SampleRun {
    explicit SampleRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "UiWidget";
    }

    int32 Call(Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiSampleContentCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    AssetCommandContext context;
    Captured captured;
};

// 한 Registry에서 읽은 HUD 트리 값이다(두 Registry를 같은 접근 범위에서 읽지 않도록 값으로 옮긴다).
struct HudFacts {
    usize widgetCount = 0;
    bool rootIsCanvas = false;
    LinearColor tints[HudBorderCount]{};
    Vec4 paddings[HudBorderCount]{};
    CanvasSlot slots[HudBorderCount]{};
    float values[HudBarCount]{};
    LinearColor fills[HudBarCount]{};
    // 막대가 제 틀의 내용인지다.
    bool barInFrame[HudBarCount]{};
};

// 트리에서 name Widget을 찾는다(없으면 null).
ObjectHandle FindHudWidget(ObjectRegistry& objects, const WidgetTree& tree,
                           StringView name) noexcept {
    auto found = tree.FindWidget(objects, name);
    return found ? found.Value() : ObjectHandle{};
}

// asset(WidgetAsset)의 HUD 값을 읽는다(objects의 소유 접근 범위를 이 안에서 연다). 하나라도 못
// 읽으면 false다.
bool ReadHudFacts(ObjectRegistry& objects, ObjectHandle asset, HudFacts& out) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widgetAsset = objects.Resolve<WidgetAsset>(access, asset);
    if (!widgetAsset) {
        return false;
    }

    auto treeBorrow =
        objects.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
    if (!treeBorrow) {
        return false;
    }

    const WidgetTree& tree = *treeBorrow.Value().Get().Value();
    auto all = tree.GetAllWidgets(objects);
    if (!all) {
        return false;
    }

    out.widgetCount = all.Value().Size();
    const ObjectHandle root = tree.RootWidget();
    out.rootIsCanvas = root == FindHudWidget(objects, tree, HudCanvasName) &&
                       static_cast<bool>(objects.Resolve<AnchorCanvasWidget>(access, root));
    for (usize index = 0; index < HudBorderCount; ++index) {
        auto border = objects.Resolve<BorderWidget>(
            access, FindHudWidget(objects, tree, HudBorderNames[index]));
        if (!border) {
            return false;
        }

        const BorderWidget& widget = *border.Value().Get().Value();
        out.tints[index] = widget.Tint();
        out.paddings[index] = widget.Padding();
        auto slot = objects.Resolve<AnchorCanvasWidgetSlot>(access, widget.Slot());
        if (!slot) {
            return false;
        }

        out.slots[index] = slot.Value().Get().Value()->Layout();
    }

    for (usize index = 0; index < HudBarCount; ++index) {
        const ObjectHandle barHandle = FindHudWidget(objects, tree, HudBarNames[index]);
        auto bar = objects.Resolve<ProgressBarWidget>(access, barHandle);
        auto frame = objects.Resolve<BorderWidget>(
            access, FindHudWidget(objects, tree, HudBorderNames[index]));
        if (!bar || !frame) {
            return false;
        }

        out.values[index] = bar.Value().Get().Value()->Value();
        out.fills[index] = bar.Value().Get().Value()->FillColor();
        auto content = frame.Value().Get().Value()->GetContent(objects);
        out.barInFrame[index] = content && content.Value() == barHandle;
    }

    return true;
}

// 메모리에서 지은 기준 HUD와 다시 연 패키지를 비교한다(종류·이름·배치·색·값).
void CheckSavedHud(Allocator& allocator, SampleRun& run, StringView project) noexcept {
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry reference(allocator, types, HudReferenceContext);
    ObjectHandle referenceAsset;
    {
        const auto referenceAccess = reference.OwnerAccess();
        ObjectAccessScope referenceScope(referenceAccess);
        auto made =
            reference.NewObject<WidgetAsset>(referenceAccess, GeneratedType<WidgetAsset>::Id());
        REQUIRE(made);
        referenceAsset = made.Value().Handle();
        REQUIRE(BuildSandboxHud(reference, referenceAsset));
    }

    HudFacts expected;
    REQUIRE(ReadHudFacts(reference, referenceAsset, expected));
    // 기준 값: 체력 틀(0번)이 기운 틀(1번)보다 위, 둘 다 왼쪽 아래 기준, 막대는 제 틀 안.
    CHECK(expected.widgetCount == HudWidgetCount);
    CHECK(expected.rootIsCanvas);
    CHECK(expected.slots[0].offset.y < expected.slots[1].offset.y);
    CHECK(expected.slots[0].anchorMin == Vec2(0, 1) && expected.slots[1].anchorMin == Vec2(0, 1));
    CHECK(expected.barInFrame[0] && expected.barInFrame[1]);

    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", project, {}, {}, false,
                        session, failure));
    EditorPackageSet& set = session.service->Packages();
    auto package = set.Open(SandboxHudAssetId);
    REQUIRE(package);
    auto asset = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    REQUIRE(asset);
    HudFacts actual;
    REQUIRE(ReadHudFacts(set.Registry(), asset.Value(), actual));
    CHECK(actual.widgetCount == expected.widgetCount);
    CHECK(actual.rootIsCanvas);
    for (usize index = 0; index < HudBorderCount; ++index) {
        CHECK(actual.tints[index] == expected.tints[index]);
        CHECK(actual.paddings[index] == expected.paddings[index]);
        CHECK(actual.slots[index] == expected.slots[index]);
    }

    for (usize index = 0; index < HudBarCount; ++index) {
        CHECK(actual.values[index] == expected.values[index]);
        CHECK(actual.fills[index] == expected.fills[index]);
        CHECK(actual.barInFrame[index]);
    }
}

} // namespace

// 성공 길: 새 프로젝트에 쓰고 `<경로> <AssetId>` 줄, 다시 열면 같은 트리다. 같은 경로에 다시
// 부르면 DuplicatePath 1이고 파일은 그대로, --replace면 같은 id로 다시 쓴다.
TEST(UiSampleContent_WritesSandboxHud) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char expected[256] = {};
    FixedStringBuilder line{Span<char>(expected)};
    REQUIRE(line.TryAppendFormat("{} {}\n", SandboxHudPath, SandboxHudAssetId));

    const StringView write[] = {projectOption.View()};
    CHECK(run.Call(write) == 0);
    CHECK(StringView(run.captured.out.View()) == line.View());
    CHECK(run.captured.error.IsEmpty());
    CHECK(scene.Exists("Content/Ui/W_SandboxHud.rasset"));
    CheckSavedHud(allocator, run, scene.root.Root());

    CHECK(run.Call(write) == 1);
    CHECK(StringView(run.captured.error.View())
              .StartsWith("ui-sample-content: DuplicatePath: /Game/Ui/W_SandboxHud: "));
    CHECK(run.captured.out.IsEmpty());

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()) == line.View());
    CHECK(run.captured.error.IsEmpty());
    CheckSavedHud(allocator, run, scene.root.Root());
}

// --replace는 경로가 비어 있으면 그냥 쓴다.
TEST(UiSampleContent_ReplaceOnEmptyProjectWrites) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-empty");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));

    const StringView replace[] = {projectOption.View(), "--replace"};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith(SandboxHudPath));
    CHECK(run.captured.error.IsEmpty());
}

// 사용법: 모르는 인수·같은 옵션 둘·빈 값·잘못된 --wait=는 2와 사용법(표준 오류), --help는 0과
// 사용법(표준 출력)이다. 사용법 위반은 프로젝트를 열지 않는다.
TEST(UiSampleContent_RejectsBadUsage) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    const StringView unknown[] = {"--force"};
    const StringView positional[] = {"/Game/Ui/W_Other"};
    const StringView twice[] = {"--replace", "--replace"};
    const StringView projectTwice[] = {"--project=a", "--project=b"};
    const StringView emptyProject[] = {"--project="};
    const StringView badWait[] = {"--wait=soon"};
    const Span<const StringView> bad[] = {unknown,      positional,   twice,
                                          projectTwice, emptyProject, badWait};
    for (Span<const StringView> args : bad) {
        CHECK(run.Call(args) == 2);
        CHECK(StringView(run.captured.error.View()).StartsWith("usage: ui-sample-content"));
        CHECK(run.captured.out.IsEmpty());
    }

    const StringView help[] = {"--help"};
    CHECK(run.Call(help) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith("usage: ui-sample-content"));
    CHECK(run.captured.error.IsEmpty());
}

} // namespace ui_sample_content_tests_file
