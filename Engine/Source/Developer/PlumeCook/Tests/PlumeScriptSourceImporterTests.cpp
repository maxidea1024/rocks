#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeScriptSourceTestSupport.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>
#include <Localization/CodeTextId.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphValidation.h>

// PU4f1a 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.14-Pu4fTests.ko.md): Plume
// 스크립트 텍스트 원본 가져오기의 양성(대표 에셋·버전 하위 객체·속성·그래프·정규 순서), Text 칸,
// 재가져오기, 원본 형식·속성·그래프·역할 음성(InvalidSource·detail·영어 로그), 할당 실패, 등록.
namespace rocks::plume_cook_test {

namespace {

constexpr StringView SourceHead =
    "{\"format\": \"rocks.plume-script-source\", \"formatVersion\": 1, ";
constexpr StringView SourceVersionA = "5c1e7a20-3b9d-4f62-8a41-0d7e93c5b2f1";
constexpr StringView SourceVersionB = "9e04b6d3-71c8-4a2e-b5f0-6c3d18a9e047";
// SourceVersionB 버전 객체 이름(Version_ + id 32자리 16진수)의 golden이다.
constexpr StringView SourceVersionBObject = "Version_9e04b6d371c84a2eb5f06c3d18a9e047";
constexpr StringView SourcePath = "Test.rplumescript";
constexpr StringView SourceInvalidTemplate = "Plume script source {Path} is invalid: {Reason}";
constexpr StringView SourceSyntaxTemplate =
    "Plume script source {Path} line {Line} column {Column}: {Message}";
constexpr StringView SourcePropertyTemplate =
    "Plume script source {Path} property {Property}: {Message}";
constexpr StringView SourceGraphNodeTemplate =
    "Plume script source {Path} graph node {Node}: {Message}";
constexpr StringView SourceUnknownTypeTemplate =
    "Plume script source {Path} graph node {Node} has unknown type {Type}";
constexpr StringView SourceGraphLineTemplate =
    "Plume script source {Path} graph line {Line} column {Column}: {Message}";
constexpr uint32 SourceUsageMask = 3;
constexpr uint32 SourceOtherUsageMask = 5;
constexpr int32 SourceMajor = 2;
// 할당 실패 시험의 시도 상한이다(넘으면 시험이 실패한다).
constexpr uint64 SourceAllocationAttempts = 20000;
// 모르는 종류 로그의 속성 글이다. MapSet은 시험 그래프의 다섯째 노드다(ScriptDoc id =
// ScriptNodeIdHigh 504c554d4543504e와 만든 차례 5).
constexpr StringView SourceUnknownTypeProperties =
    "Path=Test.rplumescript;Node=504c554d-4543-504e-0000-000000000005;Type=Plume.NoSuch;";
// Text 칸 golden 에셋 id(하위 값)와 기대 id다(DeriveGuid("Rocks.Text.Imported.v1", [에셋 id, "",
// 필드 경로]) — 식이 바뀌면 번역 catalog의 id가 모두 바뀌므로 값을 고정한다).
constexpr uint64 SourceTextAsset = 7;
constexpr Guid SourceCategoryGolden{0x0beed20707eeb18aull, 0xdfeaeee6b07bcb54ull};
constexpr Guid SourceDescriptionGolden{0x42dc4fd1a9838275ull, 0x48474d7b400a4cf5ull};
constexpr int32 SourceOtherMajor = 3;

Guid SourceGuid(StringView text) noexcept {
    auto parsed = TryParseGuid(text);
    return parsed ? parsed.Value() : Guid{};
}

// 원본 하나를 가져온다(importer·문맥·결과).
struct SourceRun {
    SourceRun(SourceEnv& env, StringView text, AssetId asset, ObjectHandle existing = {}) noexcept
        : context(env.objects, env.roots, text, asset, existing), result(importer.Import(context)) {
    }

    PlumeScriptSourceImporter importer;
    SourceImportContext context;
    Result<void> result;
};

// head 뒤 version 칸(id와 version.properties 글 — 비면 생략)과 graph 칸을 이은 원본이다.
String SourceText(Allocator& allocator, StringView properties, StringView versionId,
                  StringView versionProperties, StringView graph) noexcept {
    return SourceJoin(allocator, {SourceHead, properties, "\"version\": {\"id\": \"", versionId,
                                  "\"", versionProperties.IsEmpty() ? "" : ", \"properties\": ",
                                  versionProperties, "}, \"graph\": ", graph, "}"});
}

// 원본이 InvalidSource(InvalidArgument)와 detail로 거부되는가.
bool SourceRejects(SourceEnv& env, StringView text, uint64 detail) noexcept {
    SourceRun run(env, text, SourceAssetId(0x99));
    return !run.result && run.result.Error() == ErrorCode::InvalidArgument &&
           run.context.failCode == AssetDiagnosticCode::InvalidSource &&
           run.context.failDetail == detail;
}

// 거부 사유 로그 속성 글이다.
String SourceReason(Allocator& allocator, StringView reason) noexcept {
    return SourceJoin(allocator, {"Path=", SourcePath, ";Reason=", reason, ";"});
}

// handle의 그래프·배치를 정규 dump(Record byte)로 쓴다.
String SourceStoredGraph(SourceEnv& env, ObjectHandle version) noexcept {
    String out(env.system);
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        StringBuilder<> text(env.system);
        nodegraph::GraphTextContext context(env.allocator, env.names, env.objects,
                                            env.objects.OwnerAccess());
        nodegraph::GraphTextWriteOptions options;
        options.records = true;
        CHECK(nodegraph::WriteGraphDocumentJson(context, value.graph, &value.graphLayout, options,
                                                text)
                  .IsOk());
        CHECK(out.TryAssign(text.View()).IsOk());
    }));
    return out;
}

// version의 Text 칸 하나가 결정적 id의 Localized이고 원문이 source인가.
bool SourceTextIs(const Text& text, AssetId asset, StringView field, StringView source) noexcept {
    TextPersistentView view;
    if (!text.TryGetPersistentForm(view)) {
        return false;
    }

    const GuidByteArray assetBytes = GuidBytes(asset.value);
    const Span<const uint8> parts[] = {
        assetBytes.View(), Span<const uint8>(),
        Span<const uint8>(reinterpret_cast<const uint8*>(field.Data()), field.ByteCount())};
    const Guid id = DeriveGuid("Rocks.Text.Imported.v1", Span<const Span<const uint8>>(parts));
    return view.form == TextPersistentForm::Localized && view.source == source && view.id == id &&
           view.sourceRevision == CodeTextSourceRevision(source);
}

TextId SourceTextId(const Text& text) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) ? view.id : TextId{};
}

} // namespace

// 양성: 대표 에셋 하나와 버전 하위 객체 하나, exposedVersion·version.id = 원본 id,
// versioningEnabled 거짓, version.properties 대입(라이브러리 노출·moduleUsageMask·version.major —
// minor는 기본), 그래프 노드·간선 수와 배치, 정규 순서(원본 노드·간선 차례를 거꾸로 해도 같은 결과,
// 다시 정규화해도 같음).
TEST(PlumeCook_ScriptSourceImports) {
    SourceEnv env;
    REQUIRE(env.ready);
    SourceGraphShape shape;
    shape.layout = true;
    const String graph = SourceGraphText(env.system, shape);
    shape.reversed = true;
    const String reversed = SourceGraphText(env.system, shape);
    constexpr StringView Properties =
        "{\"libraryVisibility\": \"Library\", \"moduleUsageMask\": 3, \"version.major\": 2}";
    const String text = SourceText(env.system, "\"properties\": {\"role\": \"Module\"}, ",
                                   SourceVersionA, Properties, graph.View());
    SourceRun run(env, text.View(), SourceAssetId(1));
    REQUIRE(run.result);
    REQUIRE(!run.context.output.IsNull());
    const Guid id = SourceGuid(SourceVersionA);
    REQUIRE(!(id == Guid{}));
    CHECK(env.With<PlumeScript>(run.context.output, [&](PlumeScript& script) noexcept {
        CHECK(script.role == PlumeScriptRole::Module);
        CHECK(script.versions.Size() == 1);
        CHECK(script.exposedVersion == id);
        CHECK(!script.versioningEnabled);
    }));
    const ObjectHandle version = env.FirstVersion(run.context.output);
    REQUIRE(!version.IsNull());
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        CHECK(value.version.id == id);
        CHECK(value.version.major == SourceMajor);
        CHECK(value.version.minor == 0);
        CHECK(value.libraryVisibility == PlumeLibraryVisibility::Library);
        CHECK(value.moduleUsageMask == SourceUsageMask);
        REQUIRE(value.graph.graphs.Size() == 1);
        CHECK(value.graph.graphs[0].nodes.Size() == SourceModuleNodes);
        CHECK(value.graph.graphs[0].edges.Size() == SourceModuleEdges);
        REQUIRE(value.graphLayout.graphs.Size() == 1);
        REQUIRE(value.graphLayout.graphs[0].nodes.Size() == SourceModuleNodes);
        float sum = 0.0f;
        float expected = 0.0f;
        for (usize index = 0; index < SourceModuleNodes; ++index) {
            expected += SourceLayoutStep * static_cast<float>(index);
        }

        for (const nodegraph::NodeLayout& node : value.graphLayout.graphs[0].nodes) {
            CHECK(node.position.y == SourceLayoutY);
            sum += node.position.x;
        }

        CHECK(sum == expected);
    }));

    // 거꾸로 둔 원본도 같은 저장 그래프다.
    const String reversedText = SourceText(env.system, "\"properties\": {\"role\": \"Module\"}, ",
                                           SourceVersionA, Properties, reversed.View());
    SourceRun other(env, reversedText.View(), SourceAssetId(2));
    REQUIRE(other.result);
    const String stored = SourceStoredGraph(env, version);
    REQUIRE(!stored.IsEmpty());
    CHECK(stored.View() == SourceStoredGraph(env, env.FirstVersion(other.context.output)).View());

    // 다시 정규화해도 같다.
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        CHECK(nodegraph::CanonicalizeGraphDocument(value.graph, &value.graphLayout, env.names,
                                                   env.allocator)
                  .IsOk());
    }));
    CHECK(stored.View() == SourceStoredGraph(env, version).View());
}

// properties·version.properties 생략을 받고, role Function·DynamicInput 원본(출력 노드 역할이
// 같음)도 받는다.
TEST(PlumeCook_ScriptSourceOptionalSections) {
    SourceEnv env;
    REQUIRE(env.ready);
    {
        const String graph = SourceGraphText(env.system, {});
        const String text = SourceText(env.system, "", SourceVersionA, "", graph.View());
        SourceRun run(env, text.View(), SourceAssetId(1));
        REQUIRE(run.result);
        CHECK(env.With<PlumeScript>(run.context.output, [&](PlumeScript& script) noexcept {
            CHECK(script.role == PlumeScriptRole::Module);
            CHECK(script.versions.Size() == 1);
        }));
        CHECK(env.With<PlumeScriptVersion>(
            env.FirstVersion(run.context.output), [&](PlumeScriptVersion& value) noexcept {
                CHECK(value.libraryVisibility == PlumeLibraryVisibility::Unexposed);
                CHECK(value.moduleUsageMask == PlumeDefaultModuleUsageMask);
                CHECK(value.graphLayout.graphs.Size() <= 1);
            }));
    }

    const auto imports = [&](PlumeScriptRole role, StringView properties, uint64 asset) noexcept {
        SourceGraphShape shape;
        shape.outputRole = role;
        const String graph = SourceGraphText(env.system, shape);
        const String text = SourceText(env.system, properties, SourceVersionA, "", graph.View());
        SourceRun run(env, text.View(), SourceAssetId(asset));
        if (!run.result) {
            return false;
        }

        bool same = false;
        CHECK(env.With<PlumeScript>(
            run.context.output, [&](PlumeScript& script) noexcept { same = script.role == role; }));
        return same;
    };

    CHECK(imports(PlumeScriptRole::Function, "\"properties\": {\"role\": \"Function\"}, ", 2));
    CHECK(imports(PlumeScriptRole::DynamicInput, "\"properties\": {\"role\": \"DynamicInput\"}, ",
                  3));
    // 역할 칸 키와 열거자 이름은 대소문자를 무시한다.
    CHECK(imports(PlumeScriptRole::Function, "\"properties\": {\"ROLE\": \"function\"}, ", 4));
}

// Text 칸: category·description·keywords·changeNote·deprecationNote·experimentalNote·usageNote는
// 결정적 id의 Localized(원문 같음, 고정 에셋 id의 golden)이고 키 대소문자를 무시하며(id는 정해진
// 철자), 재가져오기에서 같은 id, 필드마다 다른 id다(뒤 셋은 9.21.14절 PUD392). 빈 문자열은 빈 Text,
// 모듈 의존 설명은 경로 필드의 Localized다. experimental은 Text가 아닌 대입 칸이다.
TEST(PlumeCook_ScriptSourceTexts) {
    SourceEnv env;
    REQUIRE(env.ready);
    const String graph = SourceGraphText(env.system, {});
    const String text =
        SourceText(env.system, "", SourceVersionA,
                   "{\"CATEGORY\": \"Forces\", \"description\": \"Adds gravity\", "
                   "\"keywords\": \"gravity force\", \"changeNote\": \"First\", "
                   "\"DeprecationNote\": \"Use another\", \"experimental\": true, "
                   "\"experimentalNote\": \"Early\", \"usageNote\": \"Place last\"}",
                   graph.View());
    const AssetId asset = SourceAssetId(SourceTextAsset);
    SourceRun run(env, text.View(), asset);
    REQUIRE(run.result);
    constexpr usize SourceTextCount = 7;
    TextId ids[SourceTextCount] = {};
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(run.context.output), [&](PlumeScriptVersion& value) noexcept {
            CHECK(SourceTextIs(value.category, asset, "category", "Forces"));
            CHECK(SourceTextIs(value.description, asset, "description", "Adds gravity"));
            CHECK(SourceTextIs(value.keywords, asset, "keywords", "gravity force"));
            CHECK(SourceTextIs(value.changeNote, asset, "changeNote", "First"));
            ids[0] = SourceTextId(value.category);
            ids[1] = SourceTextId(value.description);
            ids[2] = SourceTextId(value.keywords);
            ids[3] = SourceTextId(value.changeNote);
            CHECK(SourceTextIs(value.deprecationNote, asset, "deprecationNote", "Use another"));
            CHECK(SourceTextIs(value.experimentalNote, asset, "experimentalNote", "Early"));
            CHECK(SourceTextIs(value.usageNote, asset, "usageNote", "Place last"));
            CHECK(value.experimental);
            CHECK(!value.deprecated);
            ids[4] = SourceTextId(value.deprecationNote);
            ids[5] = SourceTextId(value.experimentalNote);
            ids[6] = SourceTextId(value.usageNote);
        }));
    CHECK(ids[0] == SourceCategoryGolden);
    CHECK(ids[1] == SourceDescriptionGolden);
    for (usize left = 0; left < SourceTextCount; ++left) {
        for (usize right = left + 1; right < SourceTextCount; ++right) {
            CHECK(!(ids[left] == ids[right]));
        }
    }

    // 재가져오기(원문 바꿈)도 같은 id다.
    const String changed =
        SourceText(env.system, "", SourceVersionA, "{\"category\": \"Physics\"}", graph.View());
    SourceRun again(env, changed.View(), asset, run.context.output);
    REQUIRE(again.result);
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(run.context.output), [&](PlumeScriptVersion& value) noexcept {
            CHECK(SourceTextIs(value.category, asset, "category", "Physics"));
            CHECK(SourceTextId(value.category) == ids[0]);
            CHECK(SourceTextIs(value.description, asset, "description", "Adds gravity"));
        }));

    // 빈 문자열은 빈 Text, 안쪽 Text(모듈 의존 설명 — asset-set은 Invariant)는 의존 이름 경로
    // 필드의 Localized다.
    const AssetId other = SourceAssetId(SourceTextAsset + 1);
    const String inner = SourceText(env.system, "", SourceVersionA,
                                    "{\"description\": \"\", \"moduleDependencies[0]\": \"{}\", "
                                    "\"moduleDependencies[0].id\": \"Forces\", "
                                    "\"moduleDependencies[0].description\": \"Needs forces\"}",
                                    graph.View());
    SourceRun nested(env, inner.View(), other);
    REQUIRE(nested.result);
    TextId forces{};
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(nested.context.output), [&](PlumeScriptVersion& value) noexcept {
            TextPersistentView view;
            CHECK(value.description.TryGetPersistentForm(view).IsOk());
            CHECK(view.form == TextPersistentForm::Empty);
            REQUIRE(value.moduleDependencies.Size() == 1);
            CHECK(SourceTextIs(value.moduleDependencies[0].description, other,
                               "moduleDependencies[Forces].description", "Needs forces"));
            forces = SourceTextId(value.moduleDependencies[0].description);
        }));

    // 의존을 앞에 더해 차례가 바뀌어도 같은 의존 설명의 id는 그대로다.
    const String reordered =
        SourceText(env.system, "", SourceVersionA,
                   "{\"moduleDependencies\": \"\", \"moduleDependencies[0]\": \"{}\", "
                   "\"moduleDependencies[0].id\": \"Solver\", \"moduleDependencies[1]\": \"{}\", "
                   "\"moduleDependencies[1].id\": \"Forces\", "
                   "\"moduleDependencies[1].description\": \"Needs forces\"}",
                   graph.View());
    SourceRun moved(env, reordered.View(), other, nested.context.output);
    REQUIRE(moved.result);
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(nested.context.output), [&](PlumeScriptVersion& value) noexcept {
            REQUIRE(value.moduleDependencies.Size() == 2);
            CHECK(SourceTextId(value.moduleDependencies[1].description) == forces);
        }));

    // UE처럼 이름이 겹치거나 빈 의존도 받는다: 같은 이름 두 번째는 #2 키, 빈 이름은 [] 키다. 이름에
    // 든 `#`·`]`·`\`는 `\`로 이스케이프해 다른 의존의 #n 키와 겹치지 않는다.
    const AssetId shared = SourceAssetId(SourceTextAsset + 2);
    const String repeated =
        SourceText(env.system, "", SourceVersionA,
                   "{\"moduleDependencies[0]\": \"{}\", \"moduleDependencies[0].id\": \"A\", "
                   "\"moduleDependencies[0].description\": \"First\", "
                   "\"moduleDependencies[1]\": \"{}\", \"moduleDependencies[1].id\": \"A\", "
                   "\"moduleDependencies[1].description\": \"Second\", "
                   "\"moduleDependencies[2]\": \"{}\", "
                   "\"moduleDependencies[2].description\": \"Unnamed\", "
                   "\"moduleDependencies[3]\": \"{}\", \"moduleDependencies[3].id\": \"A#2\", "
                   "\"moduleDependencies[3].description\": \"Hash\", "
                   "\"moduleDependencies[4]\": \"{}\", "
                   "\"moduleDependencies[4].id\": \"\uB9C8\uCC30#\uB458\", "
                   "\"moduleDependencies[4].description\": \"Friction\"}",
                   graph.View());
    SourceRun same(env, repeated.View(), shared);
    REQUIRE(same.result);
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(same.context.output), [&](PlumeScriptVersion& value) noexcept {
            REQUIRE(value.moduleDependencies.Size() == 5);
            CHECK(SourceTextIs(value.moduleDependencies[0].description, shared,
                               "moduleDependencies[A].description", "First"));
            CHECK(SourceTextIs(value.moduleDependencies[1].description, shared,
                               "moduleDependencies[A#2].description", "Second"));
            CHECK(value.moduleDependencies[2].id.IsNone());
            CHECK(SourceTextIs(value.moduleDependencies[2].description, shared,
                               "moduleDependencies[].description", "Unnamed"));
            CHECK(SourceTextIs(value.moduleDependencies[3].description, shared,
                               "moduleDependencies[A\\#2].description", "Hash"));
            CHECK(SourceTextIs(value.moduleDependencies[4].description, shared,
                               "moduleDependencies[\uB9C8\uCC30\\#\uB458].description",
                               "Friction"));
            CHECK(SourceTextId(value.moduleDependencies[3].description) !=
                  SourceTextId(value.moduleDependencies[1].description));
        }));
}

// 새 Text 칸 하나만 주면 다른 Text 칸(changeNote)은 비어 있다(칸을 이름표로 찾는다 — 9.21.14절
// PUD392, 옛 삼항식은 모르는 칸을 changeNote에 썼다). 폐기 추천 대상 패키지가 아직 없어도
// 가져오기는 성공한다(soft 참조 — 엔진 원본 34가 35보다 먼저 가져와지는 차례).
TEST(PlumeCook_ScriptSourceNewTextFields) {
    SourceEnv env;
    REQUIRE(env.ready);
    const String graph = SourceGraphText(env.system, {});
    const String text = SourceText(env.system, "", SourceVersionA,
                                   "{\"usageNote\": \"Place last\", \"deprecated\": true, "
                                   "\"deprecationRecommendation\": "
                                   "\"7a1f0c3e-5b2d-4e8f-9a61-0c2d4e6f8a10\"}",
                                   graph.View());
    const AssetId asset = SourceAssetId(SourceTextAsset + 3);
    SourceRun run(env, text.View(), asset);
    REQUIRE(run.result);
    CHECK(env.With<PlumeScriptVersion>(
        env.FirstVersion(run.context.output), [&](PlumeScriptVersion& value) noexcept {
            CHECK(SourceTextIs(value.usageNote, asset, "usageNote", "Place last"));
            CHECK(value.changeNote.IsEmpty());
            CHECK(value.deprecationNote.IsEmpty());
            CHECK(value.experimentalNote.IsEmpty());
            CHECK(value.deprecated);
            CHECK(!value.deprecationRecommendation.IsNull());
            CHECK(value.deprecationRecommendation.objectPath.IsEmpty());
        }));
}

// 재가져오기: 같은 에셋을 제자리 갱신하고(원본에 없는 칸은 지금 값), 같은 version.id면 같은 버전
// 객체를 갱신하며(대소문자 다른 Version.Major도 받음) versioningEnabled는 다시 거짓이 되고
// versions의 나머지(편집기가 더한 버전은 지움, 중복은 뗌, 다른 Outer 객체는 참조만 뗌)를 정리한다.
// 다른 version.id면 기본값의 새 버전 객체, 옛 객체는 지워지고 exposedVersion은 새 id다. 다른
// version.id의 실패한 재가져오기는 옛 버전을 그대로 둔다.
TEST(PlumeCook_ScriptSourceReimport) {
    SourceEnv env;
    REQUIRE(env.ready);
    const String graph = SourceGraphText(env.system, {});
    const String first = SourceText(env.system, "", SourceVersionA,
                                    "{\"deprecated\": true, \"moduleUsageMask\": 3}", graph.View());
    SourceRun run(env, first.View(), SourceAssetId(1));
    REQUIRE(run.result);
    const ObjectHandle asset = run.context.output;
    const ObjectHandle versionA = env.FirstVersion(asset);
    REQUIRE(!versionA.IsNull());
    // 편집기가 더한 버전(Outer = 에셋), 같은 버전의 중복, 다른 Outer의 객체를 versions에 둔다.
    auto extra = env.objects.NewObject<PlumeScriptVersion>(
        env.objects.OwnerAccess(), GeneratedType<PlumeScriptVersion>::Id(), asset, "Extra");
    auto foreign = env.objects.NewObject<PlumeScriptVersion>(
        env.objects.OwnerAccess(), GeneratedType<PlumeScriptVersion>::Id());
    REQUIRE(extra && foreign);
    const ObjectHandle extraHandle = extra.Value().Handle();
    const ObjectHandle foreignHandle = foreign.Value().Handle();
    CHECK(env.With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
        script.versioningEnabled = true;
        const ObjectHandle added[] = {extraHandle, versionA, foreignHandle};
        for (const ObjectHandle handle : added) {
            CHECK(
                env.objects.AddReference(env.objects.OwnerAccess(), asset, script.versions, handle)
                    .IsOk());
        }
    }));

    const String same = SourceText(env.system, "", SourceVersionA,
                                   "{\"moduleUsageMask\": 5, \"Version.Major\": 3}", graph.View());
    SourceRun again(env, same.View(), SourceAssetId(1), asset);
    REQUIRE(again.result);
    CHECK(again.context.output == asset);
    CHECK(env.FirstVersion(asset) == versionA);
    CHECK(env.With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
        CHECK(script.versions.Size() == 1);
        CHECK(!script.versioningEnabled);
    }));
    CHECK(!env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(), extraHandle));
    CHECK(env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(), foreignHandle));
    CHECK(env.With<PlumeScriptVersion>(versionA, [&](PlumeScriptVersion& value) noexcept {
        CHECK(value.deprecated);
        CHECK(value.moduleUsageMask == SourceOtherUsageMask);
        CHECK(value.version.major == SourceOtherMajor);
    }));

    // 다른 version.id인데 그래프·버전 칸이 틀리면 실패하고 옛 버전·versions·exposedVersion이
    // 그대로다.
    const String broken = SourceText(
        env.system, "", SourceVersionB, "",
        SourceReplace(env.system, graph.View(), "\"Plume.MapSet\"", "\"Plume.NoSuch\"").View());
    const String badField =
        SourceText(env.system, "", SourceVersionB, "{\"noSuchField\": 1}", graph.View());
    // 역할을 바꾸는 원본이 그래프 역할 검사에서 실패해도 에셋 역할은 그대로다(검사 뒤에 게시).
    const String roleChange = SourceText(env.system, "\"properties\": {\"role\": \"Function\"}, ",
                                         SourceVersionB, "", graph.View());
    const StringView failing[] = {broken.View(), badField.View(), roleChange.View()};
    for (const StringView source : failing) {
        SourceRun failed(env, source, SourceAssetId(1), asset);
        CHECK(!failed.result);
        CHECK(env.FirstVersion(asset) == versionA);
        CHECK(env.With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
            CHECK(script.role == PlumeScriptRole::Module);
            CHECK(script.versions.Size() == 1);
            CHECK(script.exposedVersion == SourceGuid(SourceVersionA));
        }));
        CHECK(env.With<PlumeScriptVersion>(
            versionA, [&](PlumeScriptVersion& value) noexcept { CHECK(value.deprecated); }));
    }

    // 새 버전 이름 Version_<B>와 Version_<B>_1을 다른 객체가 쓰고 있으면 Version_<B>_2다.
    String takenName(env.system);
    REQUIRE(takenName.TryAppend(SourceVersionBObject).IsOk());
    auto takenFirst = env.objects.NewObject<PlumeScriptVersion>(
        env.objects.OwnerAccess(), GeneratedType<PlumeScriptVersion>::Id(), asset,
        takenName.View());
    REQUIRE(takenName.TryAppend("_1").IsOk());
    auto takenSecond = env.objects.NewObject<PlumeScriptVersion>(
        env.objects.OwnerAccess(), GeneratedType<PlumeScriptVersion>::Id(), asset,
        takenName.View());
    REQUIRE(takenFirst && takenSecond);

    const String other = SourceText(env.system, "", SourceVersionB, "", graph.View());
    SourceRun replaced(env, other.View(), SourceAssetId(1), asset);
    REQUIRE(replaced.result);
    const ObjectHandle versionB = env.FirstVersion(asset);
    REQUIRE(!versionB.IsNull());
    CHECK(!(versionB == versionA));
    String versionName(env.system);
    REQUIRE(env.objects.GetName(env.objects.OwnerAccess(), versionB, versionName).IsOk());
    String expectedName(env.system);
    REQUIRE(expectedName.TryAppend(SourceVersionBObject).IsOk());
    REQUIRE(expectedName.TryAppend("_2").IsOk());
    CHECK(versionName.View() == expectedName.View());
    CHECK(env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(),
                                                  takenFirst.Value().Handle()));
    CHECK(!env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(), versionA));
    CHECK(env.With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
        CHECK(script.versions.Size() == 1);
        CHECK(script.exposedVersion == SourceGuid(SourceVersionB));
    }));
    CHECK(env.With<PlumeScriptVersion>(versionB, [&](PlumeScriptVersion& value) noexcept {
        CHECK(value.version.id == SourceGuid(SourceVersionB));
        CHECK(!value.deprecated);
        CHECK(value.moduleUsageMask == PlumeDefaultModuleUsageMask);
        CHECK(value.graph.graphs.Size() == 1);
    }));
}

// 원본 형식 음성(detail 0): JSON 문법, 최상위 모양·키, format·formatVersion, properties·version·
// version.properties 모양, version 없음·모르는 키, version.id 없음·Guid 아님·0, graph 없음·객체
// 아님.
TEST(PlumeCook_ScriptSourceRejectsShape) {
    SourceEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const String graph = SourceGraphText(env.system, {});
    const StringView g = graph.View();
    Allocator& a = env.system;
    const StringView version = "\"version\": {\"id\": \"5c1e7a20-3b9d-4f62-8a41-0d7e93c5b2f1\"}, ";

    CHECK(SourceRejects(env, "not json", 0));
    CHECK(logs.Count(LogLevel::Error, SourceSyntaxTemplate) == 1);
    CHECK(SourceRejects(env, "[1]", 0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "the top level is not an object").View()) == 1);
    CHECK(SourceRejects(
        env, SourceJoin(a, {SourceHead, "\"other\": 1, ", version, "\"graph\": ", g, "}"}).View(),
        0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "the top level has an unknown key").View()) == 1);
    CHECK(
        SourceRejects(env,
                      SourceJoin(a, {"{\"format\": \"rocks.plume-script\", \"formatVersion\": 1, ",
                                     version, "\"graph\": ", g, "}"})
                          .View(),
                      0));
    CHECK(SourceRejects(
        env, SourceJoin(a, {"{\"formatVersion\": 1, ", version, "\"graph\": ", g, "}"}).View(), 0));
    CHECK(SourceRejects(
        env,
        SourceJoin(a, {"{\"format\": \"rocks.plume-script-source\", \"formatVersion\": 2, ",
                       version, "\"graph\": ", g, "}"})
            .View(),
        0));
    CHECK(SourceRejects(env,
                        SourceJoin(a, {"{\"format\": \"rocks.plume-script-source\", ", version,
                                       "\"graph\": ", g, "}"})
                            .View(),
                        0));
    CHECK(logs.CountWith(
              LogLevel::Error, SourceInvalidTemplate,
              SourceReason(a, "format must be rocks.plume-script-source version 1").View()) == 4);
    CHECK(SourceRejects(
        env,
        SourceJoin(a, {SourceHead, "\"properties\": [1], ", version, "\"graph\": ", g, "}"}).View(),
        0));
    CHECK(SourceRejects(
        env, SourceJoin(a, {SourceHead, "\"version\": 1, \"graph\": ", g, "}"}).View(), 0));
    CHECK(SourceRejects(env, SourceJoin(a, {SourceHead, "\"graph\": ", g, "}"}).View(), 0));
    CHECK(SourceRejects(env, SourceJoin(a, {SourceHead, version, "\"graph\": 1}"}).View(), 0));
    CHECK(
        SourceRejects(env, SourceJoin(a, {SourceHead, version, "\"properties\": {}}"}).View(), 0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "properties and version must be objects and graph a "
                                         "graph document")
                             .View()) == 5);
    CHECK(SourceRejects(env, SourceText(a, "", SourceVersionA, "[1]", g).View(), 0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "version.properties must be an object").View()) == 1);
    CHECK(SourceRejects(
        env,
        SourceJoin(a, {SourceHead,
                       "\"version\": {\"id\": \"5c1e7a20-3b9d-4f62-8a41-0d7e93c5b2f1\", \"other\": "
                       "1}, \"graph\": ",
                       g, "}"})
            .View(),
        0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "version has an unknown key").View()) == 1);
    CHECK(SourceRejects(
        env, SourceJoin(a, {SourceHead, "\"version\": {}, \"graph\": ", g, "}"}).View(), 0));
    CHECK(SourceRejects(
        env, SourceJoin(a, {SourceHead, "\"version\": {\"id\": 1}, \"graph\": ", g, "}"}).View(),
        0));
    CHECK(SourceRejects(env, SourceText(a, "", "nope", "", g).View(), 0));
    CHECK(SourceRejects(
        env, SourceText(a, "", "00000000-0000-0000-0000-000000000000", "", g).View(), 0));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "version.id must be a non-zero guid").View()) == 4);
}

// 속성 음성(detail = 키 번호, version.properties는 properties 다음 번호): 쓸 수 없는 칸(대소문자
// 무시), 모르는 칸·값 대입 실패, 값 종류, Text 칸 값이 문자열 아님. 쓰기 전에 모두 검사한다.
TEST(PlumeCook_ScriptSourceRejectsProperties) {
    SourceEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const String graph = SourceGraphText(env.system, {});
    const StringView g = graph.View();
    Allocator& a = env.system;
    const auto script = [&](StringView properties, StringView versionProperties,
                            uint64 detail) noexcept {
        return SourceRejects(
            env, SourceText(a, properties, SourceVersionA, versionProperties, g).View(), detail);
    };

    CHECK(script("\"properties\": {\"versions\": 1}, ", "", 1));
    CHECK(script("\"properties\": {\"role\": \"Module\", \"ExposedVersion\": \"x\"}, ", "", 2));
    CHECK(script("\"properties\": {\"versioningEnabled\": true}, ", "", 1));
    CHECK(script("\"properties\": {\"liveConstants[0].name\": \"x\"}, ", "", 1));
    CHECK(script("\"properties\": {\"role\": \"Module\"}, ", "{\"graph\": 1}", 2));
    CHECK(script("\"properties\": {\"role\": \"Module\"}, ", "{\"graphLayout.graphs\": 1}", 2));
    CHECK(script("", "{\"deprecated\": true, \"Version.ID\": \"x\"}", 2));
    CHECK(script("", "{\"version\": \"{}\"}", 1));
    CHECK(script("\"properties\": {\"role\": \"Module\"}, ", "{\"VERSION\": \"{}\"}", 2));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "a property is reserved").View()) == 9);

    CHECK(script("\"properties\": {\"role\": \"Module\", \"noSuchField\": 1}, ", "", 2));
    CHECK(script("\"properties\": {\"role\": \"Module\"}, ", "{\"noSuchField\": 1}", 2));
    CHECK(script("", "{\"deprecated\": true, \"moduleUsageMask\": \"many\"}", 2));
    CHECK(logs.Count(LogLevel::Error, SourcePropertyTemplate) == 3);
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "a property assignment does not apply").View()) == 3);

    // 역할 칸은 임포터가 읽는다: 문자열이 아니거나 모르는 열거자 이름이면 원본 오류(detail = 키
    // 번호).
    CHECK(script("\"properties\": {\"role\": \"Nope\"}, ", "", 1));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "the role is not a script role name").View()) == 1);
    CHECK(script("\"properties\": {\"role\": [1]}, ", "", 1));
    CHECK(script("\"properties\": {\"role\": 1}, ", "", 1));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "the role is not a string").View()) == 2);

    CHECK(script("", "{\"deprecated\": null}", 1));
    CHECK(logs.CountWith(
              LogLevel::Error, SourceInvalidTemplate,
              SourceReason(a, "a property value is not a string, number or bool").View()) == 1);
    CHECK(script("\"properties\": {\"role\": \"Module\"}, ", "{\"description\": 1}", 2));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "a text property value is not a string").View()) == 1);
}

// 그래프 음성(detail 0): 그래프 텍스트 오류, 검증 오류(모르는 핀, 꺼진 출력 노드 GI13), 종류
// 검사(모르는 노드 종류 — 공통 불변식은 미해석으로 두지만 원본은 막는다), 역할 검사(role이 단계
// 역할, 출력 노드 0개·2개, 출력 노드 역할이 role과 다름).
TEST(PlumeCook_ScriptSourceRejectsGraph) {
    SourceEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    Allocator& a = env.system;
    const String graph = SourceGraphText(a, {});
    const auto rejects = [&](StringView properties, StringView graphText) noexcept {
        return SourceRejects(env, SourceText(a, properties, SourceVersionA, "", graphText).View(),
                             0);
    };

    CHECK(rejects("", "{\"format\": \"rocks.graph-document\"}"));
    CHECK(logs.Count(LogLevel::Error, SourceGraphLineTemplate) >= 1);
    CHECK(
        rejects("", SourceReplace(a, graph.View(), "\"Plume.MapSet\"", "\"Plume.NoSuch\"").View()));
    CHECK(logs.CountWith(LogLevel::Error, SourceUnknownTypeTemplate, SourceUnknownTypeProperties) ==
          1);
    CHECK(rejects("", SourceReplace(a, graph.View(), "\"Result\"", "\"NoSuchPin\"").View()));
    const uint32 nodeErrors = logs.Count(LogLevel::Error, SourceGraphNodeTemplate);
    CHECK(nodeErrors >= 1);
    SourceGraphShape disabled;
    disabled.disabledOutput = true;
    CHECK(rejects("", SourceGraphText(a, disabled).View()));
    CHECK(logs.Count(LogLevel::Error, SourceGraphNodeTemplate) > nodeErrors);

    CHECK(rejects("\"properties\": {\"role\": \"ParticleUpdate\"}, ", graph.View()));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "role must be Module, Function or DynamicInput").View()) ==
          1);
    SourceGraphShape none;
    none.outputs = 0;
    CHECK(rejects("", SourceGraphText(a, none).View()));
    SourceGraphShape two;
    two.outputs = 2;
    CHECK(rejects("", SourceGraphText(a, two).View()));
    CHECK(logs.CountWith(
              LogLevel::Error, SourceInvalidTemplate,
              SourceReason(a, "the main graph must have exactly one enabled output node").View()) ==
          2);
    SourceGraphShape function;
    function.outputRole = PlumeScriptRole::Function;
    CHECK(rejects("", SourceGraphText(a, function).View()));
    CHECK(logs.CountWith(LogLevel::Error, SourceInvalidTemplate,
                         SourceReason(a, "the output node role is not the script role").View()) ==
          1);
}

// 할당 실패는 OutOfMemory이고 진단을 남기지 않는다(어느 시도에서 실패해도 — 끝내 성공한다). 새
// 가져오기와 다른 version.id 재가져오기 둘이다. Text::Localized는 Localization 전역 allocator라 이
// 실패가 닿지 않는다. 이름 pool은 시도마다 같아 이름 등록 실패는 처음 시도들에서만 난다.
TEST(PlumeCook_ScriptSourceAllocationFailure) {
    SourceEnv env;
    REQUIRE(env.ready);
    const String graph = SourceGraphText(env.system, {});
    const String text =
        SourceText(env.system, "\"properties\": {\"role\": \"Module\"}, ", SourceVersionA,
                   "{\"category\": \"Forces\", \"deprecated\": true}", graph.View());
    usize failures = 0;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= SourceAllocationAttempts && !succeeded; ++attempt) {
        env.failing.FailOnAttempt(attempt);
        SourceRun run(env, text.View(), SourceAssetId(attempt));
        env.failing.DisableFailure();
        if (run.result) {
            succeeded = true;
            CHECK(env.With<PlumeScriptVersion>(
                env.FirstVersion(run.context.output),
                [&](PlumeScriptVersion& value) noexcept { CHECK(value.deprecated); }));
        } else {
            ++failures;
            CHECK(run.result.Error() == ErrorCode::OutOfMemory);
            CHECK(run.context.failCode == AssetDiagnosticCode::None);
        }
    }

    CHECK(succeeded && failures > 0);

    // 다른 version.id 재가져오기(새 버전·옛 버전 지움): 실패하면 옛 버전·versions가 그대로다.
    const String replaced =
        SourceText(env.system, "", SourceVersionB, "{\"category\": \"Physics\"}", graph.View());
    failures = 0;
    succeeded = false;
    for (uint64 attempt = 1; attempt <= SourceAllocationAttempts && !succeeded; ++attempt) {
        const AssetId id = SourceAssetId(SourceAllocationAttempts + attempt);
        SourceRun first(env, text.View(), id);
        REQUIRE(first.result);
        const ObjectHandle asset = first.context.output;
        const ObjectHandle old = env.FirstVersion(asset);
        env.failing.FailOnAttempt(attempt);
        SourceRun run(env, replaced.View(), id, asset);
        env.failing.DisableFailure();
        if (run.result) {
            succeeded = true;
            CHECK(!(env.FirstVersion(asset) == old));
            CHECK(!env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(), old));
        } else {
            ++failures;
            CHECK(run.result.Error() == ErrorCode::OutOfMemory);
            CHECK(run.context.failCode == AssetDiagnosticCode::None);
            CHECK(env.FirstVersion(asset) == old);
            CHECK(env.With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
                CHECK(script.versions.Size() == 1);
                CHECK(script.exposedVersion == SourceGuid(SourceVersionA));
            }));
        }
    }

    CHECK(succeeded && failures > 0);
}

// 등록: 이름 plume_script_source·확장자 rplumescript·출력 PlumeScript로 표에 오르고, state null은
// InvalidArgument다.
TEST(PlumeCook_ScriptSourceRegisters) {
    SourceEnv env;
    REQUIRE(env.ready);
    PlumeScriptSourceImporter importer;
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    REQUIRE(RegisterPlumeScriptSourceImporter(&importer, table, tokens));
    CHECK(tokens.Size() == 1);
    CHECK(table.FindByName("plume_script_source") == &importer);
    CHECK(table.FindByExtension("rplumescript") == &importer);
    CHECK(importer.Info().outputType == GeneratedType<PlumeScript>::Id());
    CHECK(importer.Info().version == PlumeScriptSourceImporterVersion);
    auto none = RegisterPlumeScriptSourceImporter(nullptr, table, tokens);
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::plume_cook_test

#endif
