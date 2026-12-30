#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureImport.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiSampleContent/SandboxInputSample.h>
#include <UiSampleContent/UiSampleContentCommandlet.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Effects/CachePanelWidget.generated.h>
#include <UiWidget/Core/NamedSlotWidget.generated.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidget.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidgetSlot.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWorld/BoundActionBarWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>

// ui-sample-content 명령 시험이다(UiToolkit 51.5절 "Sandbox HUD" —
// Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md, 51.07-Ug3Design.ko.md "UG3c 구현
// 세부" 8항 UG3c4b): 새 프로젝트에 견본 에셋(아이콘 그림 열·액션 셋·HUD context·아이콘 자료 둘·
// HUD)을 쓰고 에셋마다 `<경로> <AssetId>` 줄을 낸다. 다시 열면 HUD 트리(Widget 종류·이름· slot
// 배치·틀 색·진행 값·채움 색·화면 스택·동작 표시줄)가 메모리에서 BuildSandboxHud로 지은 것과 같고,
// 입력·아이콘 자료가 서로 잇는다. 같은 경로에 다시 부르면 DuplicatePath 1이고 파일 byte가 그대로다.
// --replace는 원본을 휴지통으로 옮겨 같은 id로 다시 쓰고(편집해 둔 값이 기준으로 돌아온다) 휴지통
// 파일을 지운다. 쓰다가 실패하면 쓴 것을 지우고 원본을 되살린다. 사용법 위반은 2와 사용법이다.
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
// 고정 부분 캐시 판 안 canvas 이름이다.
constexpr StringView HudFixedCanvasName = "HudFixedCanvas";
// HUD Widget 수다(canvas 둘, 고정 부분 캐시 판, 화면 스택, 틀 둘, 막대 둘, 조준선 둘, 동작 표시줄).
constexpr usize HudWidgetCount = 11;
// 아이콘 자료의 항목 수다(키보드 그림 둘, 패드 그림 셋).
constexpr usize SampleKeyboardIcons = 5;
constexpr usize SampleGamepadIcons = 5;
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
// 별칭을 남기려고 잠시 옮겨 두는 경로다.
constexpr StringView HudAwayPath = "/Game/Ui/W_SandboxHudAway";

// 실패하는 트리 짓기다(다시 쓰기 실패 → 원본 되돌리기 경로).
Result<void> FailingHudBuild(ObjectRegistry&, ObjectHandle) noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// BlockingHudBuild가 패키지 경로에 파일을 둘 장면이다(시험 하나가 쓰는 동안만 둔다).
CommandScene* hudBlockingScene = nullptr;

// 실패하기 전에 패키지 파일 자리를 차지해 되돌리기도 실패하게 한다(경로 점유 — DuplicatePath).
Result<void> BlockingHudBuild(ObjectRegistry&, ObjectHandle) noexcept {
    if (hudBlockingScene == nullptr || !hudBlockingScene->WriteFile(HudPackageFile, "blocked\n")) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

struct SampleRun {
    explicit SampleRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        // UiWorld의 의존 폐포가 Widget·화면·입력·텍스처 타입을 모두 든다.
        context.typeModule = "UiWorld";
        context.importers = {&RegisterTextureImporters, &textures};
        context.typeHooks = {&RegisterTextureTypeHooks, nullptr};
    }

    int32 Call(Span<const StringView> args,
               SandboxHudBuildFunction build = &BuildSandboxHud) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiSampleContentCommandWith(&context, args, output, build);
        return ran ? ran.Value() : -1;
    }

    TextureImporterSet textures;
    AssetCommandContext context;
    Captured captured;
};

// 성공 출력이다(쓰는 순서 — 그림 열, 액션 셋, context, 키보드·패드 자료, HUD).
bool ExpectedSampleLines(FixedStringBuilder& out) noexcept {
    for (const SandboxIconImage& image : SandboxIconImages()) {
        if (!out.TryAppendFormat("{} {}\n", image.path, image.id)) {
            return false;
        }
    }

    return out
        .TryAppendFormat(
            "{} {}\n{} {}\n{} {}\n{} {}\n{} {}\n{} {}\n{} {}\n", SandboxJumpActionPath,
            SandboxJumpActionAssetId, SandboxPauseActionPath, SandboxPauseActionAssetId,
            SandboxInventoryActionPath, SandboxInventoryActionAssetId, SandboxHudContextPath,
            SandboxHudContextAssetId, SandboxKeyboardIconsPath, SandboxKeyboardIconsAssetId,
            SandboxGamepadIconsPath, SandboxGamepadIconsAssetId, SandboxHudPath, SandboxHudAssetId)
        .IsOk();
}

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
    // 캔버스 끝의 두 자식이 화면 스택, 동작 표시줄 순서인지다(화면이 HUD를 덮고 표시줄은 위에
    // 남는다).
    bool screensCoverHud = false;
    CanvasSlot screensSlot{};
    // 동작 표시줄 칸·가로 배치·단추 클래스다.
    CanvasSlot actionBarSlot{};
    bool actionBarHorizontal = false;
    bool actionBarHasClass = false;
    // 틀·조준선이 모두 캐시를 켠 고정 부분 판 안에 있고, 그 판이 root의 첫 자식인지다.
    bool fixedPartsCached = false;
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

    auto screens = objects.Resolve<ScreenStackWidget>(
        access, FindHudWidget(objects, tree, SandboxHudScreensName));
    auto bar = objects.Resolve<BoundActionBarWidget>(
        access, FindHudWidget(objects, tree, SandboxHudActionBarName));
    auto canvas = objects.Resolve<AnchorCanvasWidget>(access, root);
    if (!screens || !bar || !canvas) {
        return false;
    }

    const ObjectHandle fixedHandle = FindHudWidget(objects, tree, SandboxHudFixedName);
    const ObjectHandle fixedCanvasHandle = FindHudWidget(objects, tree, HudFixedCanvasName);
    auto fixed = objects.Resolve<CachePanelWidget>(access, fixedHandle);
    auto fixedCanvas = objects.Resolve<AnchorCanvasWidget>(access, fixedCanvasHandle);
    if (!fixed || !fixedCanvas) {
        return false;
    }

    const AnchorCanvasWidget& panel = *canvas.Value().Get().Value();
    auto fixedContent = fixed.Value().Get().Value()->GetContent(objects);
    auto first = panel.GetChildAt(objects, 0);
    out.fixedPartsCached = fixed.Value().Get().Value()->CanCache() && fixedContent &&
                           fixedContent.Value() == fixedCanvasHandle && first &&
                           first.Value() == fixedHandle;
    const AnchorCanvasWidget& fixedPanel = *fixedCanvas.Value().Get().Value();
    out.fixedPartsCached = out.fixedPartsCached && fixedPanel.ChildCount() == HudBorderCount;
    for (usize index = 0; out.fixedPartsCached && index < HudBorderCount; ++index) {
        auto part = fixedPanel.GetChildAt(objects, index);
        out.fixedPartsCached =
            part && part.Value() == FindHudWidget(objects, tree, HudBorderNames[index]);
    }

    const usize children = panel.ChildCount();
    if (children < 2) {
        return false;
    }

    auto under = panel.GetChildAt(objects, children - 2);
    auto top = panel.GetChildAt(objects, children - 1);
    out.screensCoverHud =
        under && under.Value() == FindHudWidget(objects, tree, SandboxHudScreensName) && top &&
        top.Value() == FindHudWidget(objects, tree, SandboxHudActionBarName);
    auto screensSlot =
        objects.Resolve<AnchorCanvasWidgetSlot>(access, screens.Value().Get().Value()->Slot());
    auto barSlot =
        objects.Resolve<AnchorCanvasWidgetSlot>(access, bar.Value().Get().Value()->Slot());
    if (!screensSlot || !barSlot) {
        return false;
    }

    out.screensSlot = screensSlot.Value().Get().Value()->Layout();
    out.actionBarSlot = barSlot.Value().Get().Value()->Layout();
    out.actionBarHorizontal = bar.Value().Get().Value()->BoxType() == DynamicBoxType::Horizontal;
    out.actionBarHasClass = bar.Value().Get().Value()->ActionButtonClass() ==
                            ClassRef<BoundActionButtonWidget>::Of<BoundActionButtonWidget>();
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

// HUD를 다른 경로로 옮겼다가 되돌려 HUD를 가리키는 별칭 하나를 남긴다(옛 경로 → HUD 경로).
void LeaveAliasToHud(Allocator& allocator, SampleRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", project, {}, {}, true, session,
                        failure));
    AssetMoveResult away(allocator);
    REQUIRE(session.service->Move(session.lock, SandboxHudPath, HudAwayPath, away));
    AssetMoveResult back(allocator);
    REQUIRE(session.service->Move(session.lock, HudAwayPath, SandboxHudPath, back));
    CHECK(back.aliases == 1);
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
    // 기준 트리는 UiWorld 타입(동작 표시줄)까지 든 세션 타입 표로 짓는다.
    AssetTypeSession types(allocator, test::ProcessModules(), "UiWorld");
    REQUIRE(types.Start());
    ObjectRegistry reference(allocator, types.Types(), HudReferenceContext);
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
    CHECK(expected.fixedPartsCached);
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

    // 화면 스택은 HUD 위의 캔버스 전체 칸, 표시줄은 그 위 오른쪽 아래 내용 크기다.
    CHECK(expected.screensCoverHud);
    CHECK(expected.screensSlot.anchorMin == Vec2(0, 0));
    CHECK(expected.screensSlot.anchorMax == Vec2(1, 1));
    CHECK(expected.screensSlot.offset == Vec4(0, 0, 0, 0));
    CHECK(expected.actionBarSlot.anchorMin == Vec2(1, 1));
    CHECK(expected.actionBarSlot.alignment == Vec2(1, 1));
    CHECK(expected.actionBarSlot.autoSize);
    CHECK(expected.actionBarHorizontal);
    CHECK(expected.actionBarHasClass);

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
    CHECK(actual.fixedPartsCached);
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

    CHECK(actual.screensCoverHud);
    CHECK(actual.screensSlot == expected.screensSlot);
    CHECK(actual.actionBarSlot == expected.actionBarSlot);
    CHECK(actual.actionBarHorizontal);
    CHECK(actual.actionBarHasClass);
}

// 저장한 입력·아이콘 자료를 본다: 점프 액션 이름, context가 액션을 잇고 바인딩 둘, 아이콘 자료가
// 장치·패드 이름·항목(key → 그림 텍스처)을 갖고 진단이 없음, PNG 원본이 있음.
void CheckSavedSampleInputs(Allocator& allocator, SampleRun& run, CommandScene& scene) noexcept {
    for (const SandboxIconImage& image : SandboxIconImages()) {
        char source[256] = {};
        FixedStringBuilder file{Span<char>(source)};
        REQUIRE(file.TryAppendFormat("{}/{}", SandboxIconSourceDirectory, image.sourceFile));
        CHECK(scene.Exists(file.View()));
    }

    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", scene.root.Root(), {}, {},
                        false, session, failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    // 못 열면 빈 handle이다(뒤의 Resolve가 실패해 잡힌다).
    auto open = [&](AssetId id) noexcept {
        auto package = set.Open(id);
        auto asset = package ? objects.FindChild(set.Access(), package.Value(), StringView())
                             : Result<ObjectHandle>::Failure(package.Error());
        CHECK(asset);
        return asset ? asset.Value() : ObjectHandle{};
    };

    ObjectHandle images[SandboxIconImageCount] = {};
    for (usize index = 0; index < SandboxIconImageCount; ++index) {
        images[index] = open(SandboxIconImages()[index].id);
    }

    const ObjectHandle action = open(SandboxJumpActionAssetId);
    const ObjectHandle pauseAction = open(SandboxPauseActionAssetId);
    const ObjectHandle inventoryAction = open(SandboxInventoryActionAssetId);
    const ObjectHandle context = open(SandboxHudContextAssetId);
    const ObjectHandle keyboard = open(SandboxKeyboardIconsAssetId);
    const ObjectHandle gamepad = open(SandboxGamepadIconsAssetId);
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    {
        auto jump = objects.Resolve<input::InputAction>(access, action);
        REQUIRE(jump);
        CHECK(jump.Value().Get().Value()->settings.description.SourcePattern() ==
              SandboxJumpDisplayName);
        CHECK(jump.Value().Get().Value()->EffectiveId() == SandboxJumpActionAssetId.value);
        auto pause = objects.Resolve<input::InputAction>(access, pauseAction);
        REQUIRE(pause);
        CHECK(pause.Value().Get().Value()->settings.description.SourcePattern() ==
              SandboxPauseDisplayName);
        CHECK(pause.Value().Get().Value()->EffectiveId() == SandboxPauseActionAssetId.value);
        auto inventory = objects.Resolve<input::InputAction>(access, inventoryAction);
        REQUIRE(inventory);
        CHECK(inventory.Value().Get().Value()->settings.description.SourcePattern() ==
              SandboxInventoryDisplayName);
        CHECK(inventory.Value().Get().Value()->EffectiveId() ==
              SandboxInventoryActionAssetId.value);
    }

    {
        auto hud = objects.Resolve<input::InputContext>(access, context);
        REQUIRE(hud);
        const input::InputContext& value = *hud.Value().Get().Value();
        REQUIRE(value.actions.Size() == 3);
        CHECK(value.actions[0] == action);
        CHECK(value.actions[1] == pauseAction);
        CHECK(value.actions[2] == inventoryAction);
        REQUIRE(value.data.bindings.Size() == 5);
        for (usize index = 0; index < 2; ++index) {
            CHECK(value.data.bindings[index].action == SandboxJumpActionAssetId.value);
            CHECK(value.data.bindings[index].key.View() == SandboxJumpKeys[index]);
        }

        CHECK(value.data.bindings[2].action == SandboxPauseActionAssetId.value);
        CHECK(value.data.bindings[2].key.View() == SandboxPauseKey);
        for (usize index = 0; index < 2; ++index) {
            CHECK(value.data.bindings[3 + index].action == SandboxInventoryActionAssetId.value);
            CHECK(value.data.bindings[3 + index].key.View() == SandboxInventoryKeys[index]);
        }
    }

    const ObjectHandle sets[] = {keyboard, gamepad};
    const ScreenInputDevice devices[] = {ScreenInputDevice::KeyboardMouse,
                                         ScreenInputDevice::Gamepad};
    for (usize which = 0; which < 2; ++which) {
        auto icons = objects.Resolve<InputIconSet>(access, sets[which]);
        REQUIRE(icons);
        const InputIconSet& value = *icons.Value().Get().Value();
        CHECK(value.device == devices[which]);
        CHECK(value.gamepadName.View() == (which == 0 ? StringView() : SandboxGamepadName));
        const usize expectedIcons = which == 0 ? SampleKeyboardIcons : SampleGamepadIcons;
        REQUIRE(value.keyIcons.Size() == expectedIcons);
        usize matched = 0;
        for (usize entry = 0; entry < value.keyIcons.Size(); ++entry) {
            for (usize index = 0; index < SandboxIconImageCount; ++index) {
                const SandboxIconImage& image = SandboxIconImages()[index];
                if (image.device == devices[which] &&
                    value.keyIcons[entry].key.View() == image.key) {
                    CHECK(value.keyIcons[entry].icon.image.Handle() == images[index]);
                    CHECK(value.keyIcons[entry].icon.imageSize ==
                          Vec2(SandboxIconDrawSize, SandboxIconDrawSize));
                    ++matched;
                }
            }
        }

        CHECK(matched == expectedIcons);
        Array<InputIconDiagnostic> diagnostics(allocator);
        REQUIRE(value.Diagnose(diagnostics));
        CHECK(diagnostics.IsEmpty());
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
    char expected[2048] = {};
    FixedStringBuilder line{Span<char>(expected)};
    REQUIRE(ExpectedSampleLines(line));

    const StringView write[] = {projectOption.View()};
    CHECK(run.Call(write) == 0);
    CHECK(StringView(run.captured.out.View()) == line.View());
    CHECK(run.captured.error.IsEmpty());
    CHECK(scene.Exists("Content/Ui/W_SandboxHud.rasset"));
    CheckSavedHud(allocator, run, scene.root.Root());
    CheckSavedSampleInputs(allocator, run, scene);
    Array<uint8> before(allocator);
    REQUIRE(ReadSceneFile(scene, "Content/Ui/W_SandboxHud.rasset", before));

    CHECK(run.Call(write) == 1);
    // 첫 생성 경로(첫 그림)에서 멈추고 아무것도 쓰지 않는다.
    CHECK(StringView(run.captured.error.View())
              .StartsWith("ui-sample-content: DuplicatePath: /Game/Ui/Icons/T_KeySpaceBar: "));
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
    CheckSavedSampleInputs(allocator, run, scene);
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
    CHECK(error.Contains("/Game/Input/IA_SandboxJump: restored the original package\n"));
    CHECK(error.Contains("/Game/Ui/Icons/T_PadEast: restored the original package\n"));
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
    CheckSavedSampleInputs(allocator, run, scene);
}

// --replace 없이 쓰다가 실패하면(HUD는 마지막) 앞서 쓴 에셋을 모두 지운다 — 패키지가 남지 않아
// 다시 부르면 그냥 쓴다.
TEST(UiSampleContent_FailedWriteLeavesNoPackage) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-rollback");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    CHECK(run.Call(write, &FailingHudBuild) == 1);
    CHECK(run.captured.out.IsEmpty());
    CHECK(StringView(run.captured.error.View())
              .Contains("InvalidArgument: /Game/Ui/W_SandboxHud: failed to build the HUD"));
    CHECK(!StringView(run.captured.error.View()).Contains("restored"));
    CHECK(!scene.Exists("Content/Ui/Icons/T_KeySpaceBar.rasset"));
    CHECK(!scene.Exists("Content/Ui/Icons/IIS_Gamepad.rasset"));
    CHECK(!scene.Exists("Content/Input/IA_SandboxJump.rasset"));
    CHECK(!scene.Exists("Content/Input/IC_SandboxHud.rasset"));
    CHECK(!scene.Exists(HudPackageFile));

    CHECK(run.Call(write) == 0);
    CheckSavedHud(allocator, run, scene.root.Root());
    CheckSavedSampleInputs(allocator, run, scene);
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
    const StringView error(run.captured.error.View());
    CHECK(error.StartsWith("ui-sample-content: "));
    CHECK(error.Contains("AlreadyExists"));
    Array<uint8> after(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, after));
    CHECK(before.Size() == after.Size() &&
          platform::MemoryCompare(before.Data(), after.Data(), before.Size()) == 0);
    // 휴지통 자리의 파일도 그대로다.
    Array<uint8> taken(allocator);
    REQUIRE(ReadSceneFile(scene, trashFile.View(), taken));
    CHECK(taken.Size() == 6 && platform::MemoryCompare(taken.Data(), "taken\n", 6) == 0);
    CheckSavedHud(allocator, run, scene.root.Root());
}

// 되돌리기도 실패하면(패키지 자리를 다른 파일이 차지) 되돌리기 원인 줄과 "휴지통에 있다" 줄을
// 쓰고 1이다. 그 원본은 휴지통에 남고, 다른 원본은 되살린다.
TEST(UiSampleContent_ReplaceReportsWhereTheOriginalIsWhenRestoreFails) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-restore-fails");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    REQUIRE(run.Call(write) == 0);
    Array<uint8> original(allocator);
    REQUIRE(ReadSceneFile(scene, HudPackageFile, original));

    hudBlockingScene = &scene;
    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace, &BlockingHudBuild) == 1);
    hudBlockingScene = nullptr;
    const StringView error(run.captured.error.View());
    CHECK(error.Contains("InvalidArgument: /Game/Ui/W_SandboxHud: failed to build the HUD"));
    CHECK(error.Contains("DuplicatePath"));
    char trash[256] = {};
    FixedStringBuilder trashFile{Span<char>(trash)};
    REQUIRE(trashFile.TryAppendFormat("{}/{}.rasset", HudTrashDirectory, SandboxHudAssetId));
    // 휴지통 파일 경로는 프로젝트 Saved 아래 전체 경로다(파일 이름까지 같은 줄에 있다).
    char name[128] = {};
    FixedStringBuilder trashName{Span<char>(name)};
    REQUIRE(trashName.TryAppendFormat("{}.rasset\n", SandboxHudAssetId));
    const StringView whereLine =
        "/Game/Ui/W_SandboxHud: the original package could not be restored; it is at ";
    const usize where = error.Find(whereLine, StringComparison::CaseSensitive);
    REQUIRE(where != StringView::NotFound);
    const usize start = where + whereLine.ByteCount();
    const StringView rest = error.SliceBytes(start, error.ByteCount() - start);
    const usize lineEnd = rest.Find("\n", StringComparison::CaseSensitive);
    REQUIRE(lineEnd != StringView::NotFound);
    CHECK(rest.SliceBytes(0, lineEnd + 1).EndsWith(trashName.View()));
    // HUD만 되살리지 못하고 다른 원본은 되살린다(종료 코드는 1).
    CHECK(!error.Contains("/Game/Ui/W_SandboxHud: restored the original package\n"));
    CHECK(error.Contains("/Game/Input/IC_SandboxHud: restored the original package\n"));
    CHECK(error.Contains("/Game/Ui/Icons/T_KeySpaceBar: restored the original package\n"));
    Array<uint8> kept(allocator);
    REQUIRE(ReadSceneFile(scene, trashFile.View(), kept));
    CHECK(kept.Size() == original.Size() &&
          platform::MemoryCompare(kept.Data(), original.Data(), kept.Size()) == 0);
}

// HUD를 가리키던 별칭은 휴지통으로 옮길 때 지워지고, 되돌린 뒤에도 되살리지 않는다 — 되돌림
// 줄이 그 수를 적는다.
TEST(UiSampleContent_ReplaceReportsRemovedAliases) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-aliases");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView write[] = {projectOption.View()};
    REQUIRE(run.Call(write) == 0);
    LeaveAliasToHud(allocator, run, scene.root.Root());

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace, &FailingHudBuild) == 1);
    const StringView error(run.captured.error.View());
    CHECK(error.Contains("AliasRemoved"));
    CHECK(error.Contains(
        "/Game/Ui/W_SandboxHud: restored the original package (1 removed aliases are not "
        "restored)\n"));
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
    CHECK(StringView(run.captured.out.View()).Contains(SandboxHudPath));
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
    char expected[2048] = {};
    FixedStringBuilder line{Span<char>(expected)};
    REQUIRE(ExpectedSampleLines(line));
    CHECK(StringView(run.captured.out.View()) == line.View());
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

// 파생 WidgetAsset 패키지 왕복(Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md UG4a
// 4항): 부모 패키지(트리 Frame 안 slot Body)와 파생 패키지(parentAsset — 다른 패키지 Hard 참조,
// slot 내용 Accept)를 저장하고 새 세션에서 다시 열면 parentAsset·namedSlotBindings가 남고 Compile이
// 된다.
TEST(UiSampleContent_DerivedWidgetAssetSurvivesSaveAndOpen) {
    SystemAllocator allocator;
    SampleRun run(allocator);
    CommandScene scene("ui-sample-content-derived");
    REQUIRE(scene.ready);
    constexpr AssetId ParentId{Guid{0x5547344150415245ull, 1}};
    constexpr AssetId ChildId{Guid{0x5547344150415245ull, 2}};
    {
        EditSession session(run.context);
        Result<int32> failure = Result<int32>::Success(1);
        CommandletOutput output = run.captured.Output();
        REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", scene.root.Root(), {}, {},
                            true, session, failure));
        EditorPackageSet& set = session.service->Packages();
        ObjectRegistry& objects = set.Registry();
        auto parentPath = ParseLogicalPath(allocator, "/Game/Ui/W_Parent");
        auto childPath = ParseLogicalPath(allocator, "/Game/Ui/W_Child");
        REQUIRE(parentPath && childPath);
        auto parentPackage =
            set.Create(parentPath.Value(), GeneratedType<WidgetAsset>::Id(), ParentId);
        auto childPackage =
            set.Create(childPath.Value(), GeneratedType<WidgetAsset>::Id(), ChildId);
        REQUIRE(parentPackage && childPackage);
        {
            const ObjectAccessContext access = objects.OwnerAccess();
            ObjectAccessScope scope(access);
            auto parent = objects.FindChild(access, parentPackage.Value(), StringView());
            auto child = objects.FindChild(access, childPackage.Value(), StringView());
            REQUIRE(parent && child);
            const auto build = [&](ObjectHandle asset, auto&& fn) noexcept {
                auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset);
                if (!widgetAsset || !widgetAsset.Value().Get().Value()->Initialize(objects)) {
                    return false;
                }

                auto tree = objects.ResolveForWrite<WidgetTree>(
                    access, widgetAsset.Value().Get().Value()->Tree());
                return tree && fn(*widgetAsset.Value().Get().Value(), *tree.Value().Get().Value());
            };
            REQUIRE(build(parent.Value(), [&](WidgetAsset&, WidgetTree& tree) noexcept {
                auto frame =
                    tree.ConstructWidget(objects, GeneratedType<BorderWidget>::Id(), "Frame");
                auto body =
                    tree.ConstructWidget(objects, GeneratedType<NamedSlotWidget>::Id(), "Body");
                if (!frame || !body) {
                    return false;
                }

                auto border = objects.ResolveForWrite<BorderWidget>(access, frame.Value().Handle());
                return border &&
                       border.Value().Get().Value()->SetContent(objects, body.Value().Handle()) &&
                       tree.SetRoot(objects, frame.Value().Handle());
            }));
            REQUIRE(build(child.Value(), [&](WidgetAsset& asset, WidgetTree& tree) noexcept {
                auto accept =
                    tree.ConstructWidget(objects, GeneratedType<CheckBoxWidget>::Id(), "Accept");
                return accept && asset.SetParentAsset(objects, parent.Value()) &&
                       tree.SetNamedSlotContent(objects, "Body", accept.Value().Handle());
            }));
        }

        REQUIRE(set.Save(ParentId, session.lock, EditorSaveOptions{}, &session.warnings));
        REQUIRE(set.Save(ChildId, session.lock, EditorSaveOptions{}, &session.warnings));
    }

    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-sample-content-test", scene.root.Root(), {}, {},
                        false, session, failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    auto childPackage = set.Open(ChildId);
    REQUIRE(childPackage);
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto child = objects.FindChild(access, childPackage.Value(), StringView());
    REQUIRE(child);
    auto asset = objects.Resolve<WidgetAsset>(access, child.Value());
    REQUIRE(asset);
    const ObjectHandle parent = asset.Value().Get().Value()->ParentAsset();
    REQUIRE(!parent.IsNull());
    auto parentAsset = objects.Resolve<WidgetAsset>(access, parent);
    REQUIRE(parentAsset);
    CHECK(parentAsset.Value().Get().Value()->Id() == ParentId);
    auto tree = objects.Resolve<WidgetTree>(access, asset.Value().Get().Value()->Tree());
    REQUIRE(tree);
    CHECK(tree.Value().Get().Value()->NamedSlotBindings().Size() == 1);
    CHECK(!tree.Value().Get().Value()->NamedSlotContent("Body").IsNull());
    CHECK(asset.Value().Get().Value()->Compile(objects, allocator));
}

} // namespace ui_sample_content_tests_file
