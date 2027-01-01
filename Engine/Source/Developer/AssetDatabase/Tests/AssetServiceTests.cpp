#include "../../../Runtime/AssetRuntime/Tests/AssetFixtureValues.h"
#include "../../../Runtime/AssetRuntime/Tests/PackageEditing.h"
#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/Package.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Object/EditObjects.h>
#include <Object/OverrideSet.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>

// 에셋 서비스 API 시험이다(Docs/Design/AssetSystem 13절·7.1절 15 A2c3): asset-new(타입 도구
// 이름·대입·참조·저장, 타입·경로·대입·저장 거부), asset-set(경로·AssetId 대상, 대입 모두 검증,
// --force, 거부), asset-info(Edit 줄·Report 줄·JSON, 줄로 쓸 수 없는 값), asset-list(--type 파생
// 포함·등록되지 않은 타입, --under), 수명(Initialize 전·두 번·설정 오류·Content 열거 실패·집합
// 초기화 실패), 모든 할당 실패.
using namespace rocks;
namespace asset_service_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using reflection_text::TextAssignment;
using reflection_text::TextDiagnosticCode;
using reflection_text::TextDiagnostics;

namespace {

// Content 파일 이름(정렬 순)과 그 논리 경로다.
constexpr StringView ContentFiles[] = {"Base.rasset", "Derived.rasset", "Hero.rasset",
                                       "Hub.rasset",  "Leaf.rasset",    "Villain.rasset"};
constexpr usize ContentCount = sizeof(ContentFiles) / sizeof(ContentFiles[0]);

AssetServiceConfig ServiceConfig(AssetEnv& env, Project& project,
                                 const AssetTypeHookTable& hooks) noexcept {
    AssetServiceConfig config;
    config.packages = Config(env, project);
    config.packages.hooks = &hooks;
    return config;
}

bool AddContent(MemoryFileSystem& files, Sources& sources) noexcept {
    const Array<uint8>* const bytes[] = {&sources.base, &sources.derived, &sources.hero,
                                         &sources.hub,  &sources.leaf,    &sources.villain};
    for (usize index = 0; index < ContentCount; ++index) {
        if (!files.AddFile(ContentFiles[index], bytes[index]->View())) {
            return false;
        }
    }

    return true;
}

// 서비스 장면이다: 루트는 디스크 임시 디렉터리(잠금 파일), Content는 메모리(Base·Derived·Hero·Hub·
// Leaf·Villain — Hub의 CycleA·B는 없다), 빈 hook 표, 초기화한 서비스, 잡은 잠금. allocator는
// 서비스의 allocator다(할당 실패 시험이 바꾼다).
struct ServiceScene {
    ServiceScene(AssetEnv& env, Sources& sources, Allocator& allocator, TempProject& root) noexcept
        : project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          service(allocator, project.layout, ServiceConfig(env, project, hooks)) {
        ready = project.ready && project.files.Ready() && AddContent(project.files, sources) &&
                root.made && static_cast<bool>(service.Initialize());
    }

    Project project;
    AssetTypeHookTable hooks;
    AssetService service;
    bool ready = false;
};

// 같은 Content의 새 서비스로 대상의 Edit 줄을 읽는다(저장된 결과 확인).
bool ReadBack(AssetEnv& env, Project& project, const AssetTypeHookTable& hooks, StringView target,
              String& out) noexcept {
    AssetService again(env.allocator, project.layout, ServiceConfig(env, project, hooks));
    return again.Initialize() && again.Info(target, AssetInfoOptions{}, out);
}

bool Has(const String& text, StringView expected) noexcept {
    return text.View().Contains(expected, StringComparison::CaseSensitive);
}

// 대입 텍스트 목록을 대입 묶음으로 만든다.
bool MakeAssignments(Span<const StringView> texts, Array<TextAssignment>& out) noexcept {
    for (usize index = 0; index < texts.Size(); ++index) {
        TextAssignment assignment;
        if (!reflection_text::MakeTextAssignment(texts[index], static_cast<uint32>(index),
                                                 assignment) ||
            !out.TryPushBack(assignment)) {
            return false;
        }
    }

    return true;
}

bool HasDiagnostic(const TextDiagnostics& diagnostics, TextDiagnosticCode code) noexcept {
    for (usize index = 0; index < diagnostics.Count(); ++index) {
        if (diagnostics.Get(index).code == code) {
            return true;
        }
    }

    return false;
}

String IdText(Allocator& allocator, AssetId id) noexcept {
    String text(allocator);
    auto formatted = TryFormat(allocator, "{}", id);
    CHECK(formatted && text.TryAssign(formatted.Value().View()));
    return text;
}

} // namespace

// asset-new: 타입 도구 이름의 새 패키지를 만들고 대입(값·문자열·Hard·Soft 참조)을 넣어 저장한다 —
// 파일·색인 항목이 생기고 새 서비스가 같은 값을 읽는다. 파생 에셋 클래스도 만든다.
TEST(AssetService_NewCreatesAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-new");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    Array<TextAssignment> assignments(env.allocator);
    const StringView texts[] = {"value=5", "label=hi", "hard=/Game/Leaf", "soft=/Game/Hero"};
    REQUIRE(MakeAssignments(texts, assignments));
    TextDiagnostics diagnostics(env.allocator);
    Array<EditorWarning> warnings(env.allocator);
    auto made = scene.service.New(lock, "TestAsset", "/Game/Fresh/One", assignments.View(),
                                  diagnostics, &warnings);
    REQUIRE(made);
    CHECK(!made.Value().IsNull() && diagnostics.Count() == 0);
    CHECK(scene.project.files.Has("Fresh/One.rasset"));
    auto entry = scene.service.Index().FindById(made.Value());
    REQUIRE(entry);
    CHECK(entry.Value()->path.View() == "/Game/Fresh/One" &&
          entry.Value()->type == IdOf<TestAsset>());
    const EditorPackageInfo* info = scene.service.Packages().Find(made.Value());
    REQUIRE(info != nullptr);
    CHECK(!info->dirty && !info->unsaved);
    String lines(env.allocator);
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Fresh/One", lines));
    CHECK(Has(lines, "value=5\n") && Has(lines, "label=hi\n") && Has(lines, "hard=/Game/Leaf\n") &&
          Has(lines, "soft=/Game/Hero\n"));

    auto derived = scene.service.New(lock, "DerivedGameAsset", "/Game/Fresh/Two", {}, diagnostics);
    REQUIRE(derived);
    auto derivedEntry = scene.service.Index().FindById(derived.Value());
    REQUIRE(derivedEntry);
    CHECK(derivedEntry.Value()->type == IdOf<DerivedGameAsset>());
}

// asset-new 거부: 모르는 타입 이름 NotFound(진단 None), 빈 이름 InvalidArgument(진단 None), 에셋이
// 아닌 클래스·추상 에셋 클래스·struct TypeMismatch / InvalidArgument, 경로 규칙 위반 InvalidPath,
// 있는 경로 DuplicatePath, 대입 오류는 모두 모은 진단(모르는 속성·잘못된 값·풀 수 없는 참조)과
// InvalidArgument(진단 None)이고 아무것도 만들지 않는다. 저장 실패(파일 만들기 고장)는 그 오류이고
// 만든 패키지는 저장하지 않은 채 집합에 남는다. Initialize 전은 InvalidArgument다.
TEST(AssetService_NewRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-new-refusals");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    TextDiagnostics diagnostics(env.allocator);
    struct TypeCase {
        StringView type;
        AssetDiagnosticCode code;
        ErrorCode error;
    };
    const TypeCase types[] = {
        {"NoSuchType", AssetDiagnosticCode::None, ErrorCode::NotFound},
        {"", AssetDiagnosticCode::None, ErrorCode::InvalidArgument},
        {"TestPart", AssetDiagnosticCode::TypeMismatch, ErrorCode::InvalidArgument},
        {"Asset", AssetDiagnosticCode::TypeMismatch, ErrorCode::InvalidArgument},
        {"BulkDataRef", AssetDiagnosticCode::TypeMismatch, ErrorCode::InvalidArgument}};
    for (const TypeCase& item : types) {
        AssetDiagnostic failure;
        CHECK(service.New(lock, item.type, "/Game/Fresh/T", {}, diagnostics, nullptr, &failure)
                  .Error() == item.error);
        CHECK(failure.code == item.code && failure.error == item.error);
    }

    const StringView badPaths[] = {"Game/Fresh/T", "/Game//T", "/Game/T.x"};
    for (StringView path : badPaths) {
        AssetDiagnostic failure;
        CHECK(service.New(lock, "TestAsset", path, {}, diagnostics, nullptr, &failure).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::InvalidPath);
    }

    AssetDiagnostic duplicate;
    CHECK(service.New(lock, "TestAsset", "/Game/Hero", {}, diagnostics, nullptr, &duplicate)
              .Error() == ErrorCode::AlreadyExists);
    CHECK(duplicate.code == AssetDiagnosticCode::DuplicatePath);

    Array<TextAssignment> wrong(env.allocator);
    const StringView texts[] = {"nope=1", "value=abc", "hard=/Game/Missing"};
    REQUIRE(MakeAssignments(texts, wrong));
    AssetDiagnostic rejected;
    CHECK(service
              .New(lock, "TestAsset", "/Game/Fresh/Bad", wrong.View(), diagnostics, nullptr,
                   &rejected)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.code == AssetDiagnosticCode::None && diagnostics.Count() == 3);
    CHECK(HasDiagnostic(diagnostics, TextDiagnosticCode::UnknownProperty) &&
          HasDiagnostic(diagnostics, TextDiagnosticCode::InvalidValue) &&
          HasDiagnostic(diagnostics, TextDiagnosticCode::Unresolved));
    CHECK(service.Packages().Count() == 0 && !scene.project.files.Has("Fresh/Bad.rasset"));

    // 저장 실패.
    diagnostics.Clear();
    scene.project.files.faults.create = MemoryBusy;
    AssetDiagnostic saveFailure;
    auto unsaved = service.New(lock, "TestAsset", "/Game/Fresh/Unsaved", {}, diagnostics, nullptr,
                               &saveFailure);
    scene.project.files.faults.create = {};
    CHECK(!unsaved && saveFailure.code == AssetDiagnosticCode::None);
    REQUIRE(service.Packages().Count() == 1);
    CHECK(service.Packages().At(0).unsaved && service.Packages().At(0).dirty);

    // 잡지 않은 잠금.
    AssetDatabaseLock idle;
    CHECK(service.New(idle, "TestAsset", "/Game/Fresh/Locked", {}, diagnostics).Error() ==
          ErrorCode::InvalidArgument);
}

// asset-set: 경로·AssetId 대상에 대입을 모두 검증한 뒤 게시해 저장한다(새 서비스가 같은 값을
// 읽는다). 빈 대입도 저장한다. 미해결 import가 있는 패키지(Hub — CycleA 없음)는 force 없이
// MissingDependency, force면 저장하고 경고 DroppedUnresolvedImport다. 대입 오류는 모두 모은 진단과
// InvalidArgument이고 파일은 그대로다. 대상 텍스트 형식 InvalidPath, 없는 대상 NotFound, 잡지 않은
// 잠금 InvalidArgument다.
TEST(AssetService_SetAssignsAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-set");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    TextDiagnostics diagnostics(env.allocator);
    Array<TextAssignment> assignments(env.allocator);
    const StringView texts[] = {"value=9", "label=set", "hardList=/Game/Leaf,/Game/Base"};
    REQUIRE(MakeAssignments(texts, assignments));
    REQUIRE(service.Set(lock, "/Game/Hero", assignments.View(), false, diagnostics));
    String lines(env.allocator);
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Hero", lines));
    CHECK(Has(lines, "value=9\n") && Has(lines, "label=set\n") &&
          Has(lines, "hardList=/Game/Leaf,/Game/Base\n"));

    const String leaf = IdText(env.allocator, FixedId(LeafId));
    Array<TextAssignment> leafValue(env.allocator);
    const StringView leafTexts[] = {"value=3"};
    REQUIRE(MakeAssignments(leafTexts, leafValue));
    REQUIRE(service.Set(lock, leaf.View(), leafValue.View(), false, diagnostics));
    lines.Clear();
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Leaf", lines));
    CHECK(Has(lines, "value=3\n"));
    CHECK(service.Set(lock, "/Game/Villain", {}, false, diagnostics));

    // force.
    AssetDiagnostic missing;
    CHECK(service.Set(lock, "/Game/Hub", {}, false, diagnostics, nullptr, &missing).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(missing.code == AssetDiagnosticCode::MissingDependency);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(service.Set(lock, "/Game/Hub", {}, true, diagnostics, &warnings));
    bool dropped = false;
    for (const EditorWarning& warning : warnings) {
        dropped = dropped || warning.kind == EditorWarningKind::DroppedUnresolvedImport;
    }

    CHECK(dropped);

    // 대입 오류: 모두 모으고 아무것도 바꾸지 않는다.
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(scene.project.files.Bytes("Hero.rasset")));
    Array<TextAssignment> wrong(env.allocator);
    const StringView wrongTexts[] = {"nope=1", "value=abc"};
    REQUIRE(MakeAssignments(wrongTexts, wrong));
    AssetDiagnostic rejected;
    CHECK(service.Set(lock, "/Game/Hero", wrong.View(), false, diagnostics, nullptr, &rejected)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.code == AssetDiagnosticCode::None && diagnostics.Count() == 2);
    CHECK(scene.project.files.Bytes("Hero.rasset").Size() == before.Size());

    // 대상 거부.
    char upperBytes[AssetId::TextBytes];
    for (usize index = 0; index < AssetId::TextBytes; ++index) {
        const char c = leaf.Data()[index];
        upperBytes[index] = c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c;
    }

    const StringView badTargets[] = {"Hero", "/Game//Hero",
                                     StringView(upperBytes, AssetId::TextBytes),
                                     "00000000-0000-0000-0000-000000000000"};
    for (StringView target : badTargets) {
        AssetDiagnostic failure;
        CHECK(service.Set(lock, target, {}, false, diagnostics, nullptr, &failure).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::InvalidPath);
    }

    CHECK(service.Set(lock, "/Game/Nope", {}, false, diagnostics).Error() == ErrorCode::NotFound);
    const String nowhere = IdText(env.allocator, FixedId(NowhereId));
    CHECK(service.Set(lock, nowhere.View(), {}, false, diagnostics).Error() == ErrorCode::NotFound);
    AssetDatabaseLock idle;
    CHECK(service.Set(idle, "/Game/Hero", {}, false, diagnostics).Error() ==
          ErrorCode::InvalidArgument);
}

// override 집합(Docs/Design/RuntimeClassMetadata.ko.md 'A5b'): asset-set이 기준과 같은
// 값(value=0)을 넣어도 집합에 기록해 차이 형식 저장이 그 값을 쓰고, 다시 연 패키지는 파일에 있는 값
// 경로로 집합을 채운다(value 있음, 손대지 않은 label 없음).
TEST(AssetService_SetRecordsOverrides) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-overrides");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    const auto fieldId = [](StringView name) noexcept {
        for (const FieldSchema& field : TypeOf<asset_fixture::TestAsset>().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                return field.id;
            }
        }

        return Guid{};
    };
    const Guid value[] = {fieldId("value")};
    const Guid label[] = {fieldId("label")};
    // 다시 연 서비스에서 Leaf 대표 에셋의 집합을 본다.
    const auto reopened = [&](bool& hasValue, bool& hasLabel) noexcept {
        AssetService again(env.allocator, scene.project.layout,
                           ServiceConfig(env, scene.project, scene.hooks));
        if (!again.Initialize()) {
            return false;
        }

        auto package = again.Packages().Open(FixedId(LeafId));
        if (!package) {
            return false;
        }

        auto asset =
            again.Packages().Registry().FindChild(again.Packages().Access(), package.Value(), "");
        if (!asset) {
            return false;
        }

        const OverrideSet* set = again.Packages().FindOverrides(asset.Value());
        hasValue = set != nullptr && set->Contains(Span<const Guid>(value));
        hasLabel = set != nullptr && set->Contains(Span<const Guid>(label));
        return true;
    };
    bool hasValue = true;
    bool hasLabel = true;
    REQUIRE(reopened(hasValue, hasLabel));
    CHECK(!hasValue && !hasLabel);

    TextDiagnostics diagnostics(env.allocator);
    Array<TextAssignment> assignments(env.allocator);
    const StringView texts[] = {"value=0"};
    REQUIRE(MakeAssignments(texts, assignments));
    REQUIRE(scene.service.Set(lock, "/Game/Leaf", assignments.View(), false, diagnostics));
    REQUIRE(reopened(hasValue, hasLabel));
    CHECK(hasValue && !hasLabel);
}

// 기본값 되돌리기(asset-set --reset= — RuntimeClassMetadata 'A5b2 decode 명세'): 바꾼 value를
// Reset하면 기본값(0)으로 저장되고 그 override 단위가 지워진다(다시 연 서비스). 같은 단위의 Reset과
// 대입은 InvalidArgument이고 아무것도 바꾸지 않는다. 다른 단위의 Reset과 대입은 둘 다
// 적용된다(되돌리기 뒤 다시 준비하므로 Publish가 Busy가 아니다). 텍스트 묶음(asset-new 대입)에
// Reset을 넣으면 InvalidArgument다. 강한 참조 배열(ObjectRefArray) Reset은 Unsupported다.
TEST(AssetService_SetReset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-reset");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    const auto fieldId = [](StringView name) noexcept {
        for (const FieldSchema& field : TypeOf<asset_fixture::TestAsset>().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                return field.id;
            }
        }

        return Guid{};
    };
    const Guid value[] = {fieldId("value")};
    const Guid label[] = {fieldId("label")};
    const auto reopened = [&](bool& hasValue, bool& hasLabel) noexcept {
        AssetService again(env.allocator, scene.project.layout,
                           ServiceConfig(env, scene.project, scene.hooks));
        if (!again.Initialize()) {
            return false;
        }

        auto package = again.Packages().Open(FixedId(LeafId));
        if (!package) {
            return false;
        }

        auto asset =
            again.Packages().Registry().FindChild(again.Packages().Access(), package.Value(), "");
        if (!asset) {
            return false;
        }

        const OverrideSet* set = again.Packages().FindOverrides(asset.Value());
        hasValue = set != nullptr && set->Contains(Span<const Guid>(value));
        hasLabel = set != nullptr && set->Contains(Span<const Guid>(label));
        return true;
    };
    const auto reset = [](StringView path, uint32 index) noexcept {
        TextAssignment assignment;
        assignment.kind = reflection_text::AssignmentKind::Reset;
        assignment.path = path;
        assignment.sourceIndex = index;
        return assignment;
    };

    TextDiagnostics diagnostics(env.allocator);
    Array<TextAssignment> first(env.allocator);
    const StringView firstTexts[] = {"value=5"};
    REQUIRE(MakeAssignments(firstTexts, first));
    REQUIRE(scene.service.Set(lock, "/Game/Leaf", first.View(), false, diagnostics));
    bool hasValue = false;
    bool hasLabel = true;
    REQUIRE(reopened(hasValue, hasLabel));
    CHECK(hasValue && !hasLabel);

    // 같은 단위: Reset value + value=7은 거부, 아무것도 바뀌지 않는다.
    Array<TextAssignment> clash(env.allocator);
    const StringView clashTexts[] = {"value=7"};
    REQUIRE(MakeAssignments(clashTexts, clash));
    REQUIRE(clash.TryPushBack(reset("value", 1)));
    AssetDiagnostic why;
    auto clashed =
        scene.service.Set(lock, "/Game/Leaf", clash.View(), false, diagnostics, nullptr, &why);
    CHECK(!clashed && clashed.Error() == ErrorCode::InvalidArgument);
    String lines(env.allocator);
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Leaf", lines));
    CHECK(Has(lines, "value=5\n"));

    // 다른 단위: Reset value + label=fresh는 둘 다 적용된다.
    Array<TextAssignment> mixed(env.allocator);
    const StringView mixedTexts[] = {"label=fresh"};
    REQUIRE(MakeAssignments(mixedTexts, mixed));
    REQUIRE(mixed.TryPushBack(reset("value", 1)));
    REQUIRE(scene.service.Set(lock, "/Game/Leaf", mixed.View(), false, diagnostics));
    REQUIRE(reopened(hasValue, hasLabel));
    CHECK(!hasValue && hasLabel);
    lines.Clear();
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Leaf", lines));
    CHECK(Has(lines, "value=0\n") && Has(lines, "label=fresh\n"));

    // 강한 참조 배열은 분리된 값에 담지 못해 Unsupported다.
    const TextAssignment containers[] = {reset("hardList", 0)};
    auto refused = scene.service.Set(lock, "/Game/Leaf", Span<const TextAssignment>(containers),
                                     false, diagnostics);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);

    // asset-new 대입(텍스트 묶음)은 Reset을 받지 않는다.
    const TextAssignment fresh[] = {reset("value", 0)};
    auto made = scene.service.New(lock, "TestAsset", "/Game/Fresh/Reset",
                                  Span<const TextAssignment>(fresh), diagnostics);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
}

// 컨테이너 필드의 Reset이다(Docs/Design/WholeValueRevert.ko.md 3.7절): struct 배열을 기본값(빈
// 배열)으로 되돌려 저장한다. 그 배열 안쪽 대입을 함께 주면 같은 단위라 InvalidArgument이고 파일은
// 그대로다.
TEST(AssetService_ResetContainer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-reset-container");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    constexpr StringView AssetPath = "/Game/Fresh/Slots";
    TextDiagnostics diagnostics(env.allocator);
    Array<TextAssignment> filled(env.allocator);
    const StringView filledTexts[] = {"kept=3", "slots[0]={}", "slots[0].kept=5", "slots[1]={}",
                                      "slots[1].kept=6"};
    REQUIRE(MakeAssignments(filledTexts, filled));
    auto made = scene.service.New(lock, "DuplicableAsset", AssetPath, filled.View(), diagnostics);
    REQUIRE(made);
    // 클래스 기본값에 현지화한 Text가 있어 asset-info 줄로는 쓸 수 없다. 저장한 값을 새
    // 서비스로 열어 본다.
    const auto hasSlots = [&](usize count) noexcept {
        AssetService again(env.allocator, scene.project.layout,
                           ServiceConfig(env, scene.project, scene.hooks));
        REQUIRE(again.Initialize());
        EditorPackageSet& set = again.Packages();
        auto package = set.Open(made.Value());
        REQUIRE(package);
        auto representative = set.Registry().FindChild(set.Access(), package.Value(), "");
        REQUIRE(representative);
        const asset_fixture::DuplicableAsset* asset =
            Pointer<asset_fixture::DuplicableAsset>(set.Registry(), representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->kept == 3);
        REQUIRE(asset->slots.Size() == count);
        for (usize index = 0; index < count; ++index) {
            CHECK(asset->slots[index].kept == 5 + static_cast<int32>(index));
        }
    };
    hasSlots(2);

    TextAssignment reset;
    reset.kind = reflection_text::AssignmentKind::Reset;
    reset.path = "slots";
    reset.sourceIndex = 1;
    Array<TextAssignment> inside(env.allocator);
    const StringView insideTexts[] = {"slots[1].kept=7"};
    REQUIRE(MakeAssignments(insideTexts, inside));
    REQUIRE(inside.TryPushBack(reset));
    auto refused = scene.service.Set(lock, AssetPath, inside.View(), false, diagnostics);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    hasSlots(2);

    REQUIRE(scene.service.Set(lock, AssetPath, Span<const TextAssignment>(&reset, 1), false,
                              diagnostics));
    hasSlots(0);
}

namespace {

// asset-set 편집의 관찰 기록이다(앞 묶음 넷의 항목 kind·경로 단계 수, OnAfterEdit 때의 value).
class SetObserver final : public EditObserver {
public:
    explicit SetObserver(AssetService& service_) noexcept : service(service_) {
    }

    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        ++before;
        Keep(batch);
        if (!labelInBefore.IsEmpty()) {
            // 관찰자 안의 쓰기(재진입)가 객체를 바꾼다 — asset-set은 사전 준비를 다시 한다.
            auto lease = service.Packages().Registry().AcquireType(service.Packages().Access(),
                                                                   batch.objects[0]);
            PropertyPathBuffer path;
            FieldValue label(service.Packages().Registry().ObjectAllocator());
            label.kind = ValueKind::Utf8String;
            wroteInBefore = lease && ParsePropertyPath(lease.Value(), "label", path) &&
                            label.string.TryAssign(labelInBefore) &&
                            PathWrite(service.Packages().Registry(), service.Packages().Access(),
                                      batch.objects[0], path.View(), label);
        }
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        ++after;
        Keep(batch);
        if (!batch.results.IsEmpty()) {
            write = batch.results[0].write;
        }

        // 쓰기 콜백 안에서 게시·정규화가 끝났다 — 지금 값을 읽는다.
        auto lease = service.Packages().Registry().AcquireType(service.Packages().Access(),
                                                               batch.objects[0]);
        PropertyPathBuffer path;
        if (lease && ParsePropertyPath(lease.Value(), "value", path)) {
            FieldValue current(service.Packages().Registry().ObjectAllocator());
            if (PathRead(service.Packages().Registry(), service.Packages().Access(),
                         batch.objects[0], path.View(), current)) {
                valueAfter = current.signedInteger;
            }
        }
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
        ++cancelled;
    }

    AssetService& service;
    uint32 before = 0;
    uint32 after = 0;
    uint32 cancelled = 0;
    usize objects = 0;
    usize items = 0;
    EditOrigin origin = EditOrigin::User;
    EditChangeKind kinds[4] = {};
    usize steps[4] = {};
    EditWriteState write = EditWriteState::NotWritten;
    int64 valueAfter = -1;
    // 비어 있지 않으면 OnBeforeEdit 안에서 label을 이 값으로 쓴다.
    StringView labelInBefore{};
    bool wroteInBefore = false;

private:
    void Keep(const EditBatch& batch) noexcept {
        objects = batch.objects.Size();
        items = batch.items.Size();
        origin = batch.origin;
        for (usize index = 0; index < batch.items.Size() && index < 4; ++index) {
            kinds[index] = batch.items[index].kind;
            steps[index] = batch.items[index].path.steps.Size();
        }
    }
};

} // namespace

// asset-set은 편집 하나다(Docs/Design/ChangeNotification.ko.md CN-D29 — CN3c): 관찰자는
// Before·After를 한 번씩 받고(origin Tool, 객체 하나, 항목은 대입마다 — Reset 먼저 Committed |
// ResetToDefault, Set Committed, Erase ElementRemoved, 경로는 원소 단계 앞), After 때 값은 이미
// 게시됐다. 대입이 없는 명령은 편집이 아니다. 관찰자 Before 안의 쓰기가 객체를 바꾸면 다시 준비해
// 게시한다. 같은 Registry에 진행 중 Interactive가 있으면 Busy이고 아무것도 바꾸지 않는다.
TEST(AssetService_SetIsOneEdit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-set-edit");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    TextDiagnostics diagnostics(env.allocator);
    Array<TextAssignment> first(env.allocator);
    const StringView firstTexts[] = {"value=5", "hardList=/Game/Base,/Game/Leaf"};
    REQUIRE(MakeAssignments(firstTexts, first));
    REQUIRE(service.Set(lock, "/Game/Hero", first.View(), false, diagnostics));

    ObjectRegistry& registry = service.Packages().Registry();
    EditObservers observers(env.allocator);
    SetObserver observer(service);
    REQUIRE(observers.Add(observer));
    registry.SetEditObservers(&observers);

    // Set·Erase·Reset이 섞인 명령 — 항목 순서는 Reset 먼저.
    Array<TextAssignment> mixed(env.allocator);
    const StringView mixedTexts[] = {"label=edited"};
    REQUIRE(MakeAssignments(mixedTexts, mixed));
    TextAssignment erase;
    erase.kind = reflection_text::AssignmentKind::Erase;
    erase.path = "hardList[0]";
    erase.sourceIndex = 1;
    TextAssignment reset;
    reset.kind = reflection_text::AssignmentKind::Reset;
    reset.path = "value";
    reset.sourceIndex = 2;
    REQUIRE(mixed.TryPushBack(erase));
    REQUIRE(mixed.TryPushBack(reset));
    REQUIRE(service.Set(lock, "/Game/Hero", mixed.View(), false, diagnostics));
    CHECK(observer.before == 1 && observer.after == 1 && observer.cancelled == 0);
    CHECK(observer.origin == EditOrigin::Tool && observer.objects == 1 && observer.items == 3);
    CHECK(observer.kinds[0] == (EditChangeKind::Committed | EditChangeKind::ResetToDefault));
    CHECK(observer.kinds[1] == EditChangeKind::Committed);
    CHECK(observer.kinds[2] == EditChangeKind::ElementRemoved);
    CHECK(observer.steps[0] == 1 && observer.steps[1] == 1 && observer.steps[2] == 1);
    CHECK(observer.write == EditWriteState::Written && observer.valueAfter == 0);
    String lines(env.allocator);
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Hero", lines));
    CHECK(Has(lines, "value=0\n") && Has(lines, "label=edited\n") &&
          Has(lines, "hardList=/Game/Leaf\n"));

    // 대입이 없는 명령은 편집이 아니다(재구성·정규화·저장만).
    REQUIRE(service.Set(lock, "/Game/Hero", {}, false, diagnostics));
    CHECK(observer.before == 1 && observer.after == 1);

    // 관찰자 Before 안의 쓰기가 객체를 바꾸면 쓰기 콜백이 다시 준비해 게시한다(사전 준비는 Busy가
    // 됐을 것이다).
    observer.labelInBefore = "hooked";
    Array<TextAssignment> again(env.allocator);
    const StringView againTexts[] = {"value=3"};
    REQUIRE(MakeAssignments(againTexts, again));
    REQUIRE(service.Set(lock, "/Game/Hero", again.View(), false, diagnostics));
    observer.labelInBefore = {};
    CHECK(observer.wroteInBefore && observer.write == EditWriteState::Written);
    lines.Clear();
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Hero", lines));
    CHECK(Has(lines, "value=3\n") && Has(lines, "label=hooked\n"));

    // 진행 중 Interactive가 있으면 Busy — 아무것도 바꾸지 않는다.
    auto package = service.Packages().Open(FixedId(HeroId));
    REQUIRE(package);
    auto asset = registry.FindChild(service.Packages().Access(), package.Value(), "");
    REQUIRE(asset);
    auto lease = registry.AcquireType(service.Packages().Access(), asset.Value());
    REQUIRE(lease);
    PropertyPathBuffer valuePath;
    REQUIRE(ParsePropertyPath(lease.Value(), "value", valuePath));
    const ObjectHandle editing[] = {asset.Value()};
    const EditItem items[] = {{valuePath.View(), EditChangeKind::Committed}};
    {
        auto begun = InteractiveEdit::Begin(registry, service.Packages().Access(),
                                            {editing, items, EditOrigin::User});
        REQUIRE(begun);
        Array<TextAssignment> blocked(env.allocator);
        const StringView blockedTexts[] = {"value=8"};
        REQUIRE(MakeAssignments(blockedTexts, blocked));
        AssetDiagnostic why;
        auto busy =
            service.Set(lock, "/Game/Hero", blocked.View(), false, diagnostics, nullptr, &why);
        CHECK(!busy && busy.Error() == ErrorCode::Busy);
        REQUIRE(begun.Value().Cancel());
    }

    lines.Clear();
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Hero", lines));
    CHECK(Has(lines, "value=3\n"));
    CHECK(observer.after == 2);
    registry.SetEditObservers(nullptr);
}

// asset-set 항목 종류(CN-D29): key 단계로 끝나는 Set 대입은 key가 없었으면 ElementAdded(Map 새
// 항목·Set 원소 넣기), 있었으면 Committed다.
TEST(AssetService_SetElementKinds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-set-kinds");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    TextDiagnostics diagnostics(env.allocator);
    REQUIRE(service.New(lock, "ComboAsset", "/Game/Fresh/Kinds", {}, diagnostics));
    ObjectRegistry& registry = service.Packages().Registry();
    EditObservers observers(env.allocator);
    SetObserver observer(service);
    REQUIRE(observers.Add(observer));
    registry.SetEditObservers(&observers);

    Array<TextAssignment> added(env.allocator);
    const StringView addedTexts[] = {"fMap[1]=10", "fSet[3]="};
    REQUIRE(MakeAssignments(addedTexts, added));
    REQUIRE(service.Set(lock, "/Game/Fresh/Kinds", added.View(), false, diagnostics));
    CHECK(observer.items == 2);
    CHECK(observer.kinds[0] == EditChangeKind::ElementAdded);
    CHECK(observer.kinds[1] == EditChangeKind::ElementAdded);

    Array<TextAssignment> mixed(env.allocator);
    const StringView mixedTexts[] = {"fMap[1]=11", "fSet[3]=", "fMap[2]=5"};
    REQUIRE(MakeAssignments(mixedTexts, mixed));
    REQUIRE(service.Set(lock, "/Game/Fresh/Kinds", mixed.View(), false, diagnostics));
    CHECK(observer.items == 3);
    CHECK(observer.kinds[0] == EditChangeKind::Committed);
    CHECK(observer.kinds[1] == EditChangeKind::Committed);
    CHECK(observer.kinds[2] == EditChangeKind::ElementAdded);
    registry.SetEditObservers(nullptr);
}

// Weak 참조 대입(5.1절 — 같은 패키지 안만 보존): asset-set의 Weak은 대상 패키지 안의 객체만
// 받고(저장·다시 읽기에서 그대로), 다른 패키지는 진단 Unresolved로 거부한다. asset-new의 Weak은 새
// 패키지의 객체가 아직 공개 전이라 거부한다(한계 — 만든 뒤 asset-set으로 넣는다).
TEST(AssetService_WeakReferences) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-weak");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    TextDiagnostics diagnostics(env.allocator);
    REQUIRE(service.New(lock, "ComboAsset", "/Game/Fresh/Combo", {}, diagnostics));
    Array<TextAssignment> inside(env.allocator);
    const StringView insideTexts[] = {"values.cWeak.value=/Game/Fresh/Combo"};
    REQUIRE(MakeAssignments(insideTexts, inside));
    REQUIRE(service.Set(lock, "/Game/Fresh/Combo", inside.View(), false, diagnostics));
    String lines(env.allocator);
    REQUIRE(ReadBack(env, scene.project, scene.hooks, "/Game/Fresh/Combo", lines));
    CHECK(Has(lines, "values.cWeak.value=/Game/Fresh/Combo\n"));

    Array<TextAssignment> outside(env.allocator);
    const StringView outsideTexts[] = {"values.cWeak.value=/Game/Hero"};
    REQUIRE(MakeAssignments(outsideTexts, outside));
    diagnostics.Clear();
    CHECK(service.Set(lock, "/Game/Fresh/Combo", outside.View(), false, diagnostics).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(diagnostics.Count() == 1 && diagnostics.Get(0).code == TextDiagnosticCode::Unresolved);
    diagnostics.Clear();
    CHECK(
        service.New(lock, "ComboAsset", "/Game/Fresh/Other", outside.View(), diagnostics).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(diagnostics.Count() == 1 && diagnostics.Get(0).code == TextDiagnosticCode::Unresolved);
}

// 대표 에셋이 없어진 대상(리뷰 필수 — 서비스가 집합을 공개하므로 호출자가 열린 패키지의 대표 에셋을
// Discard할 수 있다): asset-info·asset-set은 NotFound(진단 None·그 패키지 id)다. 호출자의
// TypeRegistry가 닫히면 asset-list --type은 타입 조회의 ShuttingDown이다.
TEST(AssetService_DiscardedRepresentativeAndClosedTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-discarded");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    AssetService& service = scene.service;
    String out(env.allocator);
    REQUIRE(service.Info("/Game/Leaf", AssetInfoOptions{}, out));
    EditorPackageSet& packages = service.Packages();
    REQUIRE(packages.Registry().Discard(packages.Access(), RepresentativeOf(packages, LeafId)));
    REQUIRE(packages.Registry().Collect(packages.Access()));
    AssetDiagnostic failure;
    CHECK(service.Info("/Game/Leaf", AssetInfoOptions{}, out, nullptr, &failure).Error() ==
          ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::None && failure.asset == FixedId(LeafId));
    TextDiagnostics diagnostics(env.allocator);
    CHECK(service.Set(lock, "/Game/Leaf", {}, false, diagnostics).Error() == ErrorCode::NotFound);

    (void)env.types.Shutdown();
    Array<const AssetIndexEntry*> listed(env.allocator);
    CHECK(service.List("TestAsset", "", listed, &failure).Error() == ErrorCode::ShuttingDown);
    CHECK(failure.code == AssetDiagnosticCode::None);
}

// asset-info: Edit 줄(참조는 논리 경로, 색인에 없는 Soft는 AssetId), Report 줄(TestAsset은 Edit와
// 같다 — 출력 제외 플래그가 Transient뿐), JSON, AssetId 대상. 줄바꿈이 든 값은 줄로 쓸 수 없어
// Unsupported(진단 None)이고 JSON은 쓴다. 대상 거부는 asset-set과 같다.
TEST(AssetService_InfoFormats) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-info");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetService& service = scene.service;
    String lines(env.allocator);
    REQUIRE(service.Info("/Game/Hero", AssetInfoOptions{}, lines));
    const String softOnly = IdText(env.allocator, FixedId(SoftOnlyId));
    String softLine(env.allocator);
    REQUIRE(softLine.TryAssign("soft=") && softLine.TryAppend(softOnly.View()) &&
            softLine.TryAppend("\n"));
    CHECK(Has(lines, "value=7\n") && Has(lines, "hard=/Game/Base\n") &&
          Has(lines, "editorRef=/Game/Derived\n") && Has(lines, softLine.View()));
    String report(env.allocator);
    AssetInfoOptions all;
    all.all = true;
    REQUIRE(service.Info("/Game/Hero", all, report));
    CHECK(report.View() == lines.View());
    String json(env.allocator);
    AssetInfoOptions asJson;
    asJson.json = true;
    REQUIRE(service.Info("/Game/Hero", asJson, json));
    CHECK(json.View().StartsWith("{", StringComparison::CaseSensitive) &&
          Has(json, "\"value\": 7") && Has(json, "\"hard\": \"/Game/Base\""));
    const String hero = IdText(env.allocator, FixedId(HeroId));
    String byId(env.allocator);
    REQUIRE(service.Info(hero.View(), AssetInfoOptions{}, byId));
    CHECK(byId.View() == lines.View());

    // 줄로 쓸 수 없는 값.
    TestAsset* asset = Pointer<TestAsset>(service.Packages().Registry(),
                                          RepresentativeOf(service.Packages(), HeroId));
    REQUIRE(asset != nullptr);
    REQUIRE(asset->label.TryAssign("a\nb"));
    AssetDiagnostic failure;
    String broken(env.allocator);
    CHECK(service.Info("/Game/Hero", AssetInfoOptions{}, broken, nullptr, &failure).Error() ==
          ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::None);
    String brokenJson(env.allocator);
    REQUIRE(service.Info("/Game/Hero", asJson, brokenJson));
    CHECK(Has(brokenJson, "\"label\": \"a\\nb\""));

    AssetDiagnostic bad;
    CHECK(service.Info("Hero", AssetInfoOptions{}, broken, nullptr, &bad).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bad.code == AssetDiagnosticCode::InvalidPath);
    CHECK(service.Info("/Game/Nope", AssetInfoOptions{}, broken).Error() == ErrorCode::NotFound);
    const String nowhere = IdText(env.allocator, FixedId(NowhereId));
    CHECK(service.Info(nowhere.View(), AssetInfoOptions{}, broken).Error() == ErrorCode::NotFound);

    // 호출자 출력 문자열의 할당 실패(JSON은 다 만든 뒤 붙인다).
    test::NFailAllocator failingOut(env.allocator);
    String jsonOut(failingOut);
    failingOut.FailOnAttempt(1);
    CHECK(service.Info("/Game/Leaf", asJson, jsonOut, nullptr, &failure).Error() ==
          ErrorCode::OutOfMemory);
    failingOut.DisableFailure();
    CHECK(failure.code == AssetDiagnosticCode::None && jsonOut.IsEmpty());
}

// asset-list: 경로 키 순 전체, --type은 그 클래스와 파생(TestAsset 넷, BaseGameAsset은
// Base·Derived, 추상 Asset은 전체, 에셋이 아닌 클래스는 빈 목록), 모르는 이름 NotFound, struct
// TypeMismatch,
// --under는 그 디렉터리 아래만(없는 디렉터리는 빈 목록, 논리 디렉터리가 아니면 InvalidPath). 타입을
// 등록하지 않은 Registry의 서비스에서는 그 항목이 어느 --type에도 맞지 않는다.
TEST(AssetService_ListFilters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-list");
    ServiceScene scene(env, sources, env.allocator, root);
    REQUIRE(scene.ready);
    AssetService& service = scene.service;
    auto count = [&](StringView type, StringView under) noexcept -> usize {
        Array<const AssetIndexEntry*> out(env.allocator);
        auto listed = service.List(type, under, out);
        CHECK(listed);
        return out.Size();
    };
    Array<const AssetIndexEntry*> all(env.allocator);
    REQUIRE(service.List("", "", all));
    REQUIRE(all.Size() == ContentCount);
    const StringView paths[] = {"/Game/Base", "/Game/Derived", "/Game/Hero",
                                "/Game/Hub",  "/Game/Leaf",    "/Game/Villain"};
    for (usize index = 0; index < ContentCount; ++index) {
        CHECK(all[index]->path.View() == paths[index]);
    }

    CHECK(count("TestAsset", "") == 4);
    CHECK(count("BaseGameAsset", "") == 2);
    CHECK(count("DerivedGameAsset", "") == 1);
    CHECK(count("Asset", "") == ContentCount);
    CHECK(count("TestPart", "") == 0);
    CHECK(count("TestAsset", "/Game/Nowhere") == 0);
    AssetDiagnostic failure;
    Array<const AssetIndexEntry*> out(env.allocator);
    CHECK(service.List("NoSuchType", "", out, &failure).Error() == ErrorCode::NotFound);
    CHECK(service.List("BulkDataRef", "", out, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(service.List("", "Game", out, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::InvalidPath);
    // 호출자 목록의 할당 실패.
    test::NFailAllocator failingOut(env.allocator);
    Array<const AssetIndexEntry*> outOfMemory(failingOut);
    failingOut.FailOnAttempt(1);
    CHECK(service.List("", "", outOfMemory, &failure).Error() == ErrorCode::OutOfMemory);
    failingOut.DisableFailure();
    CHECK(failure.code == AssetDiagnosticCode::None && outOfMemory.IsEmpty());

    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(scene.project.layout, 0));
    TextDiagnostics diagnostics(env.allocator);
    REQUIRE(service.New(lock, "TestAsset", "/Game/Fresh/Listed", {}, diagnostics));
    CHECK(count("", "/Game/Fresh") == 1 && count("TestAsset", "") == 5);

    // 타입을 등록하지 않은 Registry(AssetRuntime 타입만)의 서비스.
    TypeRegistry bare(env.allocator);
    ModuleRegistration registration(bare, env.allocator);
    REQUIRE(RegisterAssetRuntimeTypes(registration));
    {
        AssetServiceConfig config = ServiceConfig(env, scene.project, scene.hooks);
        config.packages.types = &bare;
        AssetService other(env.allocator, scene.project.layout, config);
        REQUIRE(other.Initialize());
        Array<const AssetIndexEntry*> listed(env.allocator);
        REQUIRE(other.List("Asset", "", listed));
        CHECK(listed.IsEmpty());
        REQUIRE(other.List("", "", listed));
        CHECK(listed.Size() == ContentCount + 1);
    }

    CHECK(registration.Unregister());
    CHECK(bare.Shutdown());
}

// 수명: Initialize 전에는 모든 함수가 InvalidArgument(진단 None), 두 번째 Initialize·타입이나 파일
// 시스템 없는 설정 InvalidArgument, Content가 파일이면 색인 Rebuild의 오류, 집합 설정 오류(파일
// 캐시 용량 0)는 집합 Initialize의 InvalidArgument다.
TEST(AssetService_Lifecycle) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("service-life");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready() && AddContent(project.files, sources));
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    TextDiagnostics diagnostics(env.allocator);
    {
        AssetService idle(env.allocator, project.layout, ServiceConfig(env, project, hooks));
        AssetDiagnostic failure;
        String out(env.allocator);
        Array<const AssetIndexEntry*> listed(env.allocator);
        CHECK(idle.New(lock, "TestAsset", "/Game/X", {}, diagnostics, nullptr, &failure).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(idle.Set(lock, "/Game/Hero", {}, false, diagnostics, nullptr, &failure).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(idle.Info("/Game/Hero", AssetInfoOptions{}, out, nullptr, &failure).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(idle.List("", "", listed, &failure).Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::None);
        REQUIRE(idle.Initialize());
        CHECK(idle.Initialize().Error() == ErrorCode::InvalidArgument);
    }

    AssetServiceConfig noTypes = ServiceConfig(env, project, hooks);
    noTypes.packages.types = nullptr;
    AssetServiceConfig noFiles = ServiceConfig(env, project, hooks);
    noFiles.packages.files = nullptr;
    AssetServiceConfig noCache = ServiceConfig(env, project, hooks);
    noCache.packages.fileCacheCapacity = 0;
    const AssetServiceConfig* const configs[] = {&noTypes, &noFiles, &noCache};
    for (const AssetServiceConfig* config : configs) {
        AssetService broken(env.allocator, project.layout, *config);
        CHECK(broken.Initialize().Error() == ErrorCode::InvalidArgument);
    }

    // Content가 파일(실제 디스크).
    TempProject fileRoot("service-content-file");
    REQUIRE(fileRoot.made);
    String content(env.allocator);
    REQUIRE(content.TryAssign(fileRoot.Root()) && content.TryAppend("/Content"));
    {
        platform::File file;
        REQUIRE(file.Open(platform::PhysicalFileSystem(), content.View().Data(),
                          content.View().ByteCount(), platform::FileOpenMode::CreateAlways));
        REQUIRE(file.Close());
    }

    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(fileRoot.Root(), StringView()));
    AssetServiceConfig physical = ServiceConfig(env, project, hooks);
    physical.packages.files = &platform::PhysicalFileSystem();
    AssetService onFile(env.allocator, layout, physical);
    CHECK(!onFile.Initialize());
}

namespace {

// 할당 실패 시험의 한 번이다: 실패하지 않는 allocator로 장면을 만든 뒤 서비스 allocator의
// attempt번째 할당을 실패시켜 run을 부른다. 실패면 OutOfMemory, 실패가 없어지면 true다.
template <class Run>
bool SweepOnce(AssetEnv& env, Sources& sources, uint64 attempt, Run&& run,
               uint32& failures) noexcept {
    TempProject root("service-alloc");
    test::NFailAllocator failing(env.allocator);
    ServiceScene scene(env, sources, failing, root);
    AssetDatabaseLock lock;
    const bool ready = scene.ready && static_cast<bool>(lock.Acquire(scene.project.layout, 0));
    CHECK(ready);
    if (!ready) {
        return true;
    }

    failing.FailOnAttempt(attempt);
    const ErrorCode error = run(scene.service, lock);
    const bool triggered = failing.Attempts() >= attempt;
    failing.DisableFailure();
    if (!triggered) {
        CHECK(error == ErrorCode::None);
        return true;
    }

    // 대체 경로가 있는 할당(GC 참조 표 — trace로 대신한다)은 실패해도 성공한다.
    if (error != ErrorCode::None) {
        CHECK(error == ErrorCode::OutOfMemory);
        ++failures;
    }

    return false;
}

} // namespace

// 할당 실패: New(대입·참조 포함 — 초기화가 참조 대상 패키지를
// 연다)·Set·Info(줄·JSON)·List(--type)의 서비스 allocator 할당을 하나씩 실패시키면
// OutOfMemory이고(대체 경로가 있는 할당은 성공), 실패가 없어지면 성공한다. 이 시험이 Create의 표
// 자리를 초기화 앞에 잡던 결함(초기화의 열기가 그 자리를 써 공개 뒤 삽입이 실패했다)을 찾았다.
TEST(AssetService_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    Array<TextAssignment> assignments(env.allocator);
    const StringView texts[] = {"value=5", "label=a long label value", "hard=/Game/Leaf",
                                "soft=/Game/Hero", "hardList=/Game/Base,/Game/Leaf"};
    REQUIRE(MakeAssignments(texts, assignments));
    using Step = ErrorCode (*)(AssetService&, AssetDatabaseLock&, Span<const TextAssignment>,
                               Allocator&) noexcept;
    const Step steps[] = {
        [](AssetService& service, AssetDatabaseLock& lock, Span<const TextAssignment> inputs,
           Allocator& allocator) noexcept {
            TextDiagnostics diagnostics(allocator);
            auto made = service.New(lock, "TestAsset", "/Game/Fresh/Alloc", inputs, diagnostics);
            return made ? ErrorCode::None : made.Error();
        },
        [](AssetService& service, AssetDatabaseLock& lock, Span<const TextAssignment> inputs,
           Allocator& allocator) noexcept {
            TextDiagnostics diagnostics(allocator);
            auto set = service.Set(lock, "/Game/Villain", inputs, false, diagnostics);
            return set ? ErrorCode::None : set.Error();
        },
        [](AssetService& service, AssetDatabaseLock&, Span<const TextAssignment>,
           Allocator& allocator) noexcept {
            String out(allocator);
            auto shown = service.Info("/Game/Hero", AssetInfoOptions{}, out);
            return shown ? ErrorCode::None : shown.Error();
        },
        [](AssetService& service, AssetDatabaseLock&, Span<const TextAssignment>,
           Allocator& allocator) noexcept {
            String out(allocator);
            AssetInfoOptions json;
            json.json = true;
            auto shown = service.Info("/Game/Hero", json, out);
            return shown ? ErrorCode::None : shown.Error();
        },
        [](AssetService& service, AssetDatabaseLock&, Span<const TextAssignment>,
           Allocator& allocator) noexcept {
            Array<const AssetIndexEntry*> out(allocator);
            auto listed = service.List("TestAsset", "", out);
            return listed ? ErrorCode::None : listed.Error();
        }};
    for (Step step : steps) {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            const bool done = SweepOnce(
                env, sources, attempt,
                [&](AssetService& service, AssetDatabaseLock& lock) noexcept {
                    return step(service, lock, assignments.View(), env.allocator);
                },
                failures);
            if (done) {
                break;
            }
        }

        CHECK(failures > 0);
    }
}

} // namespace asset_service_tests_file
