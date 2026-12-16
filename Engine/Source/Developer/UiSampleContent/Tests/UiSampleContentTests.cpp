#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiSampleContent/UiSampleContentCommandlet.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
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
// 경로에 다시 부르면 DuplicatePath 1이고 파일 byte가 그대로다. --replace는 원본을 휴지통으로 옮겨
// 같은 id로 다시 쓰고(편집해 둔 값이 기준으로 돌아온다) 휴지통 파일을 지운다. 사용법 위반은 2와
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
// BuildSandboxHud의 진행 값이다(SandboxHud.cpp 상수 — setter가 값을 버리는 회귀를 잡는다).
constexpr float HudHealthValue = 0.72f;
constexpr float HudEnergyValue = 0.45f;
// --replace 시험이 패키지에 미리 써 두는 체력 값이다.
constexpr float HudEditedHealthValue = 0.1f;
// --replace 휴지통 파일이다(Saved/UiSampleContent/Trash/<AssetId>.rasset).
constexpr StringView HudTrashDirectory = "Saved/UiSampleContent/Trash";
// 기준 트리 Registry 문맥이다.
constexpr ContextId HudReferenceContext{0x5553433154535431ull, 1};
// HUD를 참조하는 메뉴 패키지다(ImageWidget resource soft 참조 — --replace 뒤에도 같은 id로
// 이어지는지 본다).
constexpr StringView HudMenuPath = "/Game/Ui/W_Menu";
constexpr StringView HudMenuFile = "Content/Ui/W_Menu.rasset";
constexpr AssetId HudMenuAssetId{Guid{0x4d454e5530303031ull, 0x5553433154455354ull}};
constexpr StringView HudPackageFile = "Content/Ui/W_SandboxHud.rasset";

// 실패하는 트리 짓기다(다시 쓰기 실패 → 원본 되돌리기 경로).
Result<void> FailingHudBuild(ObjectRegistry&, ObjectHandle) noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

struct SampleRun {
    explicit SampleRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "UiWidget";
    }

    int32 Call(Span<const StringView> args,
               SandboxHudBuildFunction build = &BuildSandboxHud) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiSampleContentCommandWith(&context, args, output, build);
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
    // 저장한 막대 모양이다(styled가 false면 정하지 않음).
    bool styled[HudBarCount]{};
    WidgetProgressBarStyle styles[HudBarCount]{};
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
        const auto& style = bar.Value().Get().Value()->GetWidgetStyle();
        out.styled[index] = style.HasValue();
        if (style) {
            out.styles[index] = *style;
        }

        auto content = frame.Value().Get().Value()->GetContent(objects);
        out.barInFrame[index] = content && content.Value() == barHandle;
    }

    return true;
}

// 프로젝트 파일 byte를 읽는다(없거나 못 읽으면 false).
bool ReadSceneFile(CommandScene& scene, StringView relative, Array<uint8>& out) noexcept {
    char path[512] = {};
    FixedStringBuilder builder{Span<char>(path)};
    if (!builder.TryAppendFormat("{}/{}", scene.root.Root(), relative)) {
        return false;
    }

    platform::File file;
    uint64 bytes = 0;
    if (!file.Open(platform::PhysicalFileSystem(), builder.View().Data(),
                   builder.View().ByteCount(), platform::FileOpenMode::ReadExisting) ||
        !file.Size(bytes) || !out.TryResize(static_cast<usize>(bytes))) {
        return false;
    }

    return static_cast<bool>(file.ReadExact(out.Data(), out.Size()).status) &&
           static_cast<bool>(file.Close());
}

// 저장된 HUD의 체력 막대 값을 value로 바꿔 저장한다(--replace가 다시 쓰는지 보려고).
void EditSavedHealthValue(Allocator& allocator, SampleRun& run, StringView project,
                          float value) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", project, {}, {}, true, session,
                        failure));
    EditorPackageSet& set = session.service->Packages();
    auto package = set.Open(SandboxHudAssetId);
    REQUIRE(package);
    ObjectRegistry& objects = set.Registry();
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        auto widgetAsset = objects.Resolve<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        auto tree = objects.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
        REQUIRE(tree);
        const ObjectHandle barHandle =
            FindHudWidget(objects, *tree.Value().Get().Value(), HudBarNames[0]);
        auto bar = objects.ResolveForWrite<ProgressBarWidget>(access, barHandle);
        REQUIRE(bar);
        REQUIRE(bar.Value().Get().Value()->SetValue(value));
    }

    REQUIRE(set.MarkDirty(SandboxHudAssetId));
    REQUIRE(set.Save(SandboxHudAssetId, session.lock, EditorSaveOptions{}, &session.warnings));
}

// HUD를 resource로 참조하는 메뉴 패키지(HudMenuPath — Image 하나)를 저장한다.
void WriteReferencingMenu(Allocator& allocator, SampleRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", project, {}, {}, true, session,
                        failure));
    auto menuPath = ParseLogicalPath(allocator, HudMenuPath);
    REQUIRE(menuPath);
    EditorPackageSet& set = session.service->Packages();
    auto package = set.Create(menuPath.Value(), GeneratedType<WidgetAsset>::Id(), HudMenuAssetId);
    REQUIRE(package);
    ObjectRegistry& objects = set.Registry();
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        REQUIRE(widgetAsset.Value().Get().Value()->Initialize(objects));
        auto tree =
            objects.ResolveForWrite<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto image = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ImageWidget>::Id(), "Preview");
        REQUIRE(image);
        REQUIRE(tree.Value().Get().Value()->SetRoot(objects, image.Value().Handle()));
        auto imageBorrow = objects.ResolveForWrite<ImageWidget>(access, image.Value().Handle());
        REQUIRE(imageBorrow);
        REQUIRE(imageBorrow.Value().Get().Value()->SetResource(SandboxHudAssetId));
    }

    REQUIRE(set.Save(HudMenuAssetId, session.lock, EditorSaveOptions{}, &session.warnings));
}

// 색인에서 HUD를 참조하는 패키지에 메뉴가 있는지다(읽기 세션).
bool MenuReferencesHud(Allocator& allocator, SampleRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    if (!OpenSession(output, allocator, "ui-sample-content-test", project, {}, {}, false, session,
                     failure)) {
        return false;
    }

    Array<const AssetIndexEntry*> referencers(allocator);
    if (!session.service->Index().Referencers(SandboxHudAssetId, AllDependencyKinds, referencers)) {
        return false;
    }

    auto hud = session.service->Index().FindById(SandboxHudAssetId);
    return hud && referencers.Size() == 1 && referencers[0]->id == HudMenuAssetId;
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
    // 기준 값이 상수와 같다: 체력 빨강 계열·기운 파랑 계열.
    CHECK(expected.values[0] == HudHealthValue);
    CHECK(expected.values[1] == HudEnergyValue);
    CHECK(expected.fills[0].r > expected.fills[0].g && expected.fills[0].r > expected.fills[0].b);
    CHECK(expected.fills[1].b > expected.fills[1].r && expected.fills[1].b > expected.fills[1].g);
    // 채움은 흰 단색이라 채움 색이 그대로 나온다(51.5절 "Widget 스타일 저장").
    for (usize index = 0; index < HudBarCount; ++index) {
        CHECK(expected.styled[index]);
        CHECK(expected.styles[index].fillImage.tint == LinearColor(1, 1, 1, 1));
        CHECK(expected.styles[index].fillImage.drawAs == WidgetBrushDrawType::Image);
    }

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
        CHECK(actual.styled[index]);
        CHECK(actual.styles[index] == expected.styles[index]);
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
    Array<uint8> before(allocator);
    REQUIRE(ReadSceneFile(scene, "Content/Ui/W_SandboxHud.rasset", before));

    CHECK(run.Call(write) == 1);
    CHECK(StringView(run.captured.error.View())
              .StartsWith("ui-sample-content: DuplicatePath: /Game/Ui/W_SandboxHud: "));
    CHECK(run.captured.out.IsEmpty());
    Array<uint8> after(allocator);
    REQUIRE(ReadSceneFile(scene, "Content/Ui/W_SandboxHud.rasset", after));
    CHECK(before.Size() == after.Size() &&
          platform::MemoryCompare(before.Data(), after.Data(), before.Size()) == 0);

    EditSavedHealthValue(allocator, run, scene.root.Root(), HudEditedHealthValue);
    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()) == line.View());
    CHECK(run.captured.error.IsEmpty());
    CheckSavedHud(allocator, run, scene.root.Root());
    char trash[256] = {};
    FixedStringBuilder trashFile{Span<char>(trash)};
    REQUIRE(trashFile.TryAppendFormat("{}/{}.rasset", HudTrashDirectory, SandboxHudAssetId));
    CHECK(!scene.Exists(trashFile.View()));
}

// --replace 다시 쓰기가 실패하면 원본(편집해 둔 값 그대로)을 되돌리고 원래 실패 코드를 낸다.
// 휴지통 파일은 남지 않는다.
TEST(UiSampleContent_ReplaceRestoresTheOriginalWhenWritingFails) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-restore");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    REQUIRE(run.Call(write) == 0);
    EditSavedHealthValue(allocator, run, scene.root.Root(), HudEditedHealthValue);
    Array<uint8> before(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, before));

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace, &FailingHudBuild) == 1);
    CHECK(run.captured.out.IsEmpty());
    const StringView error(run.captured.error.View());
    CHECK(error.Contains("InvalidArgument: /Game/Ui/W_SandboxHud: failed to build the HUD"));
    CHECK(error.Contains("/Game/Ui/W_SandboxHud: restored the original package\n"));
    Array<uint8> after(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, after));
    CHECK(before.Size() == after.Size() &&
          platform::MemoryCompare(before.Data(), after.Data(), before.Size()) == 0);
    char trash[256] = {};
    FixedStringBuilder trashFile{Span<char>(trash)};
    REQUIRE(trashFile.TryAppendFormat("{}/{}.rasset", HudTrashDirectory, SandboxHudAssetId));
    CHECK(!scene.Exists(trashFile.View()));

    // 되돌린 패키지는 다시 --replace할 수 있다.
    CHECK(run.Call(replace) == 0);
    CheckSavedHud(allocator, run, scene.root.Root());
}

// 휴지통에 같은 이름이 있으면 옮기기 전에 실패하고 원본은 그대로다.
TEST(UiSampleContent_ReplaceKeepsTheOriginalWhenTheTrashIsTaken) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-trash");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    REQUIRE(run.Call(write) == 0);
    Array<uint8> before(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, before));
    REQUIRE(scene.MakeDirectory("Saved"));
    REQUIRE(scene.MakeDirectory("Saved/UiSampleContent"));
    REQUIRE(scene.MakeDirectory(HudTrashDirectory));
    char trash[256] = {};
    FixedStringBuilder trashFile{Span<char>(trash)};
    REQUIRE(trashFile.TryAppendFormat("{}/{}.rasset", HudTrashDirectory, SandboxHudAssetId));
    REQUIRE(scene.WriteFile(trashFile.View(), "taken\n"));

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 1);
    CHECK(run.captured.out.IsEmpty());
    CHECK(StringView(run.captured.error.View()).StartsWith("ui-sample-content: "));
    Array<uint8> after(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, after));
    CHECK(before.Size() == after.Size() &&
          platform::MemoryCompare(before.Data(), after.Data(), before.Size()) == 0);
    CheckSavedHud(allocator, run, scene.root.Root());
}

// 참조자가 있어도 --replace하고, 참조는 같은 id로 이어진다(참조자 파일은 그대로).
TEST(UiSampleContent_ReplaceKeepsReferencersPointingAtTheHud) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-referencer");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    REQUIRE(run.Call(write) == 0);
    WriteReferencingMenu(allocator, run, scene.root.Root());
    CHECK(MenuReferencesHud(allocator, run, scene.root.Root()));
    Array<uint8> menuBefore(allocator);
    REQUIRE(ReadSceneFile(scene, HudMenuFile, menuBefore));

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith(SandboxHudPath));
    CHECK(MenuReferencesHud(allocator, run, scene.root.Root()));
    Array<uint8> menuAfter(allocator);
    REQUIRE(ReadSceneFile(scene, HudMenuFile, menuAfter));
    CHECK(menuBefore.Size() == menuAfter.Size() &&
          platform::MemoryCompare(menuBefore.Data(), menuAfter.Data(), menuBefore.Size()) == 0);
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
