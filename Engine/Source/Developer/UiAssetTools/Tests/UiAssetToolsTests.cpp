#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiAssetTools/WidgetAssetCook.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelConversions.generated.h>
#include <Object/PropertyPath.h>

// UI 에셋 도구 시험이다(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md UG5):
//   - validate --ui: 좋은·나쁜 WidgetAsset이 섞인 프로젝트에서 RUI 줄·요약·종료 코드 1, 고친 뒤 0,
//     경로 인자, 사용법
//   - WidgetAsset 쿠킹 처리기: 나쁜 에셋을 InvalidWidgetAsset(detail = RUI 번호)으로 거절, 고친
//     에셋은 쿠킹 패키지를 쓴다, 등록·정체성
using namespace rocks;
namespace ui_asset_tools_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::ui;

namespace {

constexpr AssetId GoodId{Guid{0x5549415454455354ull, 1}};
constexpr AssetId BadId{Guid{0x5549415454455354ull, 2}};
// navigation 대상이 없는 안정 ID다(트리에 없는 값).
constexpr Guid MissingTarget{0x5255493130303900ull, 0x99};

struct ValidateRun {
    explicit ValidateRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &rocks::test::ProcessModules();
        context.typeModule = "UiWidget";
    }

    int32 Call(Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiValidateCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    AssetCommandContext context;
    Captured captured;
};

// asset 트리에 root CheckBox "Box"를 둔다(explicit이 참이면 Box의 아래쪽 규칙을 target으로 — 빈
// target이면 Box 자기). Box의 handle이다.
ObjectHandle BuildWidgetAsset(ObjectRegistry& objects, ObjectHandle asset, bool explicitRule,
                              Guid target) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset);
    if (!widgetAsset || !widgetAsset.Value().Get().Value()->Initialize(objects)) {
        return ObjectHandle{};
    }

    auto tree =
        objects.ResolveForWrite<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
    if (!tree) {
        return ObjectHandle{};
    }

    auto box = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<CheckBoxWidget>::Id(), "Box");
    if (!box || !tree.Value().Get().Value()->SetRoot(objects, box.Value().Handle())) {
        return ObjectHandle{};
    }

    if (explicitRule) {
        auto widget = objects.ResolveForWrite<Widget>(access, box.Value().Handle());
        if (!widget) {
            return ObjectHandle{};
        }

        const Guid resolved = target == Guid{} ? widget.Value().Get().Value()->StableId() : target;
        if (!widget.Value().Get().Value()->SetNavigationRule(FocusDirection::Down,
                                                             NavigationRule::Explicit, resolved)) {
            return ObjectHandle{};
        }
    }

    return box.Value().Handle();
}

// 프로젝트에 W_Good(규칙 없음)과 W_Bad(대상 없는 Explicit 규칙)를 저장한다.
void WriteValidateProject(Allocator& allocator, ValidateRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-test", project, {}, {}, true, session,
                        failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    const struct {
        StringView path;
        AssetId id;
        bool broken;
    } assets[] = {{"/Game/Ui/W_Good", GoodId, false}, {"/Game/Ui/W_Bad", BadId, true}};
    for (const auto& item : assets) {
        auto path = ParseLogicalPath(allocator, item.path);
        REQUIRE(path);
        auto package = set.Create(path.Value(), GeneratedType<WidgetAsset>::Id(), item.id);
        REQUIRE(package);
        {
            ObjectAccessScope scope(objects.OwnerAccess());
            auto asset = objects.FindChild(objects.OwnerAccess(), package.Value(), StringView());
            REQUIRE(asset);
            REQUIRE(!BuildWidgetAsset(objects, asset.Value(), item.broken,
                                      item.broken ? MissingTarget : Guid{})
                         .IsNull());
        }

        REQUIRE(set.Save(item.id, session.lock, EditorSaveOptions{}, &session.warnings));
    }
}

// W_Bad의 규칙을 자기 대상으로 고친다.
void FixValidateProject(Allocator& allocator, ValidateRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-test", project, {}, {}, true, session,
                        failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    auto package = set.Open(BadId);
    REQUIRE(package);
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        auto widgetAsset = objects.Resolve<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        auto tree = objects.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto widget =
            objects.ResolveForWrite<Widget>(access, tree.Value().Get().Value()->RootWidget());
        REQUIRE(widget);
        REQUIRE(widget.Value().Get().Value()->SetNavigationRule(
            FocusDirection::Down, NavigationRule::Explicit,
            widget.Value().Get().Value()->StableId()));
    }

    REQUIRE(set.MarkDirty(BadId));
    REQUIRE(set.Save(BadId, session.lock, EditorSaveOptions{}, &session.warnings));
}

// 도구 이름 field의 필드 id다(없으면 빈 값).
Guid ValidateFieldId(ObjectRegistry& objects, ObjectHandle object, StringView field) noexcept {
    PropertyPathBuffer path;
    if (!ParsePropertyPath(objects, objects.OwnerAccess(), object, field, path)) {
        return {};
    }

    return path.steps[0].fieldId;
}

// 프로젝트에 W_Notify(conversion이면 W_Convert)를 저장한다: Box 하나와 Manual 정의 Model(CheckBox).
// 결합은 통지 없는 소스 indeterminate → Box.checked OneWay(RUI1015 — 53.5.3절 5항), conversion이면
// Not(Model.checked) 변환을 둔 TwoWay(RUI1017 — 53.5.3절 7항)다.
void WriteNotifyProject(Allocator& allocator, ValidateRun& run, StringView project,
                        bool conversion = false) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-test", project, {}, {}, true, session,
                        failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    auto path =
        ParseLogicalPath(allocator, conversion ? "/Game/Ui/W_Convert" : "/Game/Ui/W_Notify");
    REQUIRE(path);
    auto package = set.Create(path.Value(), GeneratedType<WidgetAsset>::Id(), BadId);
    REQUIRE(package);
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        const ObjectHandle box = BuildWidgetAsset(objects, asset.Value(), false, Guid{});
        REQUIRE(!box.IsNull());
        auto widget = objects.Resolve<Widget>(access, box);
        REQUIRE(widget);
        const Guid stableId = widget.Value().Get().Value()->StableId();
        auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        auto data = widgetAsset.Value().Get().Value()->CreateExtension(
            objects, GeneratedType<ViewModelAssetData>::Id());
        REQUIRE(data);
        auto models = objects.ResolveForWrite<ViewModelAssetData>(access, data.Value().Handle());
        REQUIRE(models);
        constexpr Guid NotifyModel{0x5255493130313500ull, 1};
        constexpr Guid NotifyBinding{0x5255493130313500ull, 2};
        ViewModelDefinition definition(allocator);
        definition.id = NotifyModel;
        REQUIRE(definition.name.TryAssign("Model"));
        definition.type = GeneratedType<CheckBoxWidget>::Id();
        REQUIRE(models.Value().Get().Value()->AddDefinition(definition));
        const Guid checked = ValidateFieldId(objects, box, "checked");
        if (!conversion) {
            REQUIRE(models.Value().Get().Value()->AddBinding(
                {.id = NotifyBinding,
                 .source = NotifyModel,
                 .sourceField = ValidateFieldId(objects, box, "indeterminate"),
                 .widget = stableId,
                 .targetField = checked}));
        } else {
            REQUIRE(
                models.Value().Get().Value()->AddBinding({.id = NotifyBinding,
                                                          .widget = stableId,
                                                          .targetField = checked,
                                                          .mode = ViewModelBindingMode::TwoWay}));
            auto function = objects.Types().FindFunctionByName(
                GeneratedType<ViewModelConversions>::Id(), "Not");
            REQUIRE(function);
            ViewModelConversionArgument argument(allocator);
            argument.source = NotifyModel;
            argument.sourceField = checked;
            ViewModelConversion invert(allocator);
            invert.binding = NotifyBinding;
            invert.owner = GeneratedType<ViewModelConversions>::Id();
            invert.function = function.Value().Schema().id;
            REQUIRE(invert.arguments.TryPushBack(Move(argument)));
            REQUIRE(models.Value().Get().Value()->AddConversion(invert));
        }
    }

    REQUIRE(set.Save(BadId, session.lock, EditorSaveOptions{}, &session.warnings));
}

// 프로젝트에 W_Anim을 저장한다: Box 하나와 애니메이션 Slide. event면 controller에 없는 함수의
// 이벤트 키(RUI1019 — 53.6.3절 1항), 아니면 Box에 없는 속성 "glow"의 색 트랙(RUI1018 — 53.6.2절
// 4항)이다.
void WriteAnimationProject(Allocator& allocator, ValidateRun& run, StringView project,
                           bool event) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-test", project, {}, {}, true, session,
                        failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    auto path = ParseLogicalPath(allocator, "/Game/Ui/W_Anim");
    REQUIRE(path);
    auto package = set.Create(path.Value(), GeneratedType<WidgetAsset>::Id(), BadId);
    REQUIRE(package);
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        const ObjectHandle box = BuildWidgetAsset(objects, asset.Value(), false, Guid{});
        REQUIRE(!box.IsNull());
        auto widget = objects.Resolve<Widget>(access, box);
        REQUIRE(widget);
        const Guid stableId = widget.Value().Get().Value()->StableId();
        auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        auto clip = widgetAsset.Value().Get().Value()->CreateAnimation(objects, "Slide");
        REQUIRE(clip);
        auto animation = objects.ResolveForWrite<WidgetAnimation>(access, clip.Value().Handle());
        REQUIRE(animation);
        if (event) {
            constexpr Guid MissingFunction{0x5255493130313900ull, 1};
            REQUIRE(animation.Value().Get().Value()->AddEventKey(0.5f, MissingFunction));
        } else {
            TangentCurve curve(allocator);
            REQUIRE(curve.TryAddKey(0, 0));
            REQUIRE(curve.TryAddKey(1, 1));
            REQUIRE(objects.Names() != nullptr);
            auto glow = objects.Names()->TryIntern("glow");
            REQUIRE(glow);
            REQUIRE(animation.Value().Get().Value()->SetPropertyTrack(
                stableId, false, WidgetAnimationChannel::ColorR, glow.Value(), curve));
        }
    }

    REQUIRE(set.Save(BadId, session.lock, EditorSaveOptions{}, &session.warnings));
}

// validate --ui를 W_Anim 프로젝트에 돌려 줄 line이 있는지 본다.
void ValidateAnimationLine(bool event, const char* scene, StringView line) noexcept {
    SystemAllocator allocator;
    ValidateRun run(allocator);
    CommandScene root(scene);
    REQUIRE(root.ready);
    WriteAnimationProject(allocator, run, root.root.Root(), event);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", root.root.Root()));
    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    CHECK(StringView(run.captured.error.View()).Contains(line));
    CHECK(StringView(run.captured.out.View()) == "validate: 1 widget assets, 1 failed\n");
}

} // namespace

// validate --ui: 대상에 없는 애니메이션 속성은 RUI1018 줄과 종료 코드 1이다(53.6.2절 4항).
TEST(UiAssetTools_ValidateReportsAnimationPropertyInvalid) {
    ValidateAnimationLine(false, "ui-asset-tools-validate-anim-property",
                          "validate: RUI1018: /Game/Ui/W_Anim: AnimationPropertyInvalid: widget ");
}

// validate --ui: controller에 없는 이벤트 키 함수는 RUI1019 줄과 종료 코드 1이다(53.6.3절 1항).
TEST(UiAssetTools_ValidateReportsAnimationEventInvalid) {
    ValidateAnimationLine(true, "ui-asset-tools-validate-anim-event",
                          "validate: RUI1019: /Game/Ui/W_Anim: AnimationEventInvalid: widget ");
}

// validate --ui: 통지 없는 ViewModel 결합은 RUI1015 줄과 종료 코드 1이다(53.5.3절 5항).
TEST(UiAssetTools_ValidateReportsViewModelNotifyMissing) {
    SystemAllocator allocator;
    ValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-validate-notify");
    REQUIRE(scene.ready);
    WriteNotifyProject(allocator, run, scene.root.Root());
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    CHECK(StringView(run.captured.error.View())
              .Contains("validate: RUI1015: /Game/Ui/W_Notify: ViewModelNotifyMissing: widget "));
    CHECK(StringView(run.captured.out.View()) == "validate: 1 widget assets, 1 failed\n");
}

// validate --ui: 양방향 결합의 변환은 RUI1017 줄과 종료 코드 1이다(53.5.3절 7항).
TEST(UiAssetTools_ValidateReportsViewModelConversionInvalid) {
    SystemAllocator allocator;
    ValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-validate-conversion");
    REQUIRE(scene.ready);
    WriteNotifyProject(allocator, run, scene.root.Root(), true);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    CHECK(StringView(run.captured.error.View())
              .Contains("validate: RUI1017: /Game/Ui/W_Convert: ViewModelConversionInvalid: "
                        "widget "));
    CHECK(StringView(run.captured.out.View()) == "validate: 1 widget assets, 1 failed\n");
}

// validate --ui: 나쁜 에셋 하나면 RUI 줄과 요약, 1이다. 고치면 0, 경로 인자는 그 패키지만 본다.
// --ui가 없거나 모르는 옵션이면 2와 사용법이다.
TEST(UiAssetTools_ValidateReportsBrokenWidgetAssets) {
    SystemAllocator allocator;
    ValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-validate");
    REQUIRE(scene.ready);
    WriteValidateProject(allocator, run, scene.root.Root());
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));

    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    CHECK(StringView(run.captured.error.View())
              .Contains("validate: RUI1009: /Game/Ui/W_Bad: NavigationTargetMissing: widget "));
    CHECK(!StringView(run.captured.error.View()).Contains("W_Good"));
    CHECK(StringView(run.captured.out.View()) == "validate: 2 widget assets, 1 failed\n");

    const StringView good[] = {"--ui", projectOption.View(), "/Game/Ui/W_Good"};
    CHECK(run.Call(good) == 0);
    CHECK(StringView(run.captured.out.View()) == "validate: 1 widget assets, 0 failed\n");

    FixValidateProject(allocator, run, scene.root.Root());
    CHECK(run.Call(all) == 0);
    CHECK(StringView(run.captured.out.View()) == "validate: 2 widget assets, 0 failed\n");
    CHECK(run.captured.error.IsEmpty());

    const StringView noKind[] = {projectOption.View()};
    const StringView unknown[] = {"--ui", "--deep"};
    const Span<const StringView> bad[] = {noKind, unknown};
    for (Span<const StringView> args : bad) {
        CHECK(run.Call(args) == 2);
        CHECK(StringView(run.captured.error.View()).StartsWith("usage: validate"));
    }
}

// 쿠킹 처리기: 나쁜 에셋은 InvalidWidgetAsset(detail = 1009)으로 거절, 고친 에셋은 쿠킹 패키지를
// 쓴다. 등록과 정체성.
TEST(UiAssetTools_WidgetAssetCookRejectsBrokenAssets) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWidgetTypes(env.modules));
    ObjectRegistry& registry = *env.source;
    const auto access = registry.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = NewPackage(registry, access, asset_test::FixedId(0x5549), PackageKind::Editor);
    REQUIRE(made);
    const ObjectHandle package = made.Value().Handle();
    const ObjectHandle asset =
        asset_test::Make<Asset>(registry, TypeIdOf<WidgetAsset>(), package, "");
    REQUIRE(!asset.IsNull());
    const ObjectHandle box = BuildWidgetAsset(registry, asset, true, MissingTarget);
    REQUIRE(!box.IsNull());

    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    AssetIndexEntry entry(env.allocator);
    entry.id = asset_test::FixedId(0x5549);
    REQUIRE(entry.path.TryAssign("/Game/Ui/W_Cook"));
    MemoryBulkSource bulk(env.allocator);
    const auto cook = [&](MemoryPackageSink& sink, AssetDiagnostic& failure) noexcept {
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &registry;
        context.access = access;
        context.package = package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &sink;
        context.failure = &failure;
        WidgetAssetCookProcessor processor;
        return processor.Cook(context);
    };

    {
        MemoryPackageSink sink(env.allocator);
        AssetDiagnostic failure;
        auto cooked = cook(sink, failure);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::NotFound);
        CHECK(failure.code == AssetDiagnosticCode::InvalidWidgetAsset);
        CHECK(failure.detail ==
              static_cast<uint64>(WidgetCompileDiagnosticCode::NavigationTargetMissing));
        CHECK(failure.asset == entry.id);
        CHECK(sink.Bytes().IsEmpty());
    }

    {
        auto widget = registry.ResolveForWrite<Widget>(access, box);
        REQUIRE(widget);
        REQUIRE(widget.Value().Get().Value()->SetNavigationRule(
            FocusDirection::Down, NavigationRule::Explicit,
            widget.Value().Get().Value()->StableId()));
    }

    {
        MemoryPackageSink sink(env.allocator);
        AssetDiagnostic failure;
        CHECK(cook(sink, failure));
        CHECK(!sink.Bytes().IsEmpty());
    }

    DefaultCookProcessor fallback;
    CookProcessorTable processors(env.allocator, env.types, fallback);
    WidgetAssetCookProcessor processor;
    REQUIRE(RegisterWidgetAssetCookProcessor(&processor, processors));
    auto found = processors.Find(TypeIdOf<WidgetAsset>());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
    CHECK(RegisterWidgetAssetCookProcessor(nullptr, processors).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!(processor.Identity().processor == DefaultCookProcessorId.processor));
}

} // namespace ui_asset_tools_tests_file
