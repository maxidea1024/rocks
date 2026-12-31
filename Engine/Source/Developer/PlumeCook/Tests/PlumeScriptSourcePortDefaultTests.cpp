#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeScriptSourceTestSupport.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/PlumePortDefaultObjects.generated.h>

// PU8e2 시험이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.8절·9.11.12절):
// 원본 version.portDefaults 가져오기(holder·class·속성·테이블), 다시 가져오기(원소 바꿈·지움·키
// 없앰 → 옛 객체 Discard), 원소 오류마다 InvalidSource·detail 번호(앞 대입 수의 합)·영어 로그, 대입
// 칸 예약, 할당 실패(새 가져오기·판을 남기는 다시 가져오기).
// 키 없는 원본의 출력이 바뀌지 않음은 엔진 패키지 검사(PlumeCook_EnginePackagesCurrent — 원본을
// 다시 가져온 결과와 커밋한 패키지를 칸마다 대조, PlumeCook_EnginePackageFieldsCovered — 대조 칸이
// 스키마 전부)가 덮는다.
namespace rocks::plume_cook_test {

namespace {

constexpr StringView PortSourceHead =
    "{\"format\": \"rocks.plume-script-source\", \"formatVersion\": 1, ";
constexpr StringView PortSourceVersion = "8d2f4b61-7a3e-4c95-b0e8-1f6a93d27c54";
// 앞 대입 칸이다(속성 하나 + 버전 속성 하나 — 첫 원소 detail은 3, 둘째 원소는 4).
constexpr StringView PortSourceProperties = "{\"role\": \"Module\"}";
constexpr StringView PortSourceVersionProperties = "{\"category\": \"Test\"}";
constexpr uint64 PortSourceFirstDetail = 3;
constexpr StringView PortSourceFirstDetailText = "3";
// 배열 자체의 오류 detail이다(원소가 아님).
constexpr uint64 PortSourceArrayDetail = 0;
constexpr StringView PortSourceArrayDetailText = "0";
constexpr StringView PortSourceSecondDetailText = "4";
// 버전 속성이 둘이면 첫 원소 detail은 4, 버전 속성을 생략하면 2다(합 규칙).
constexpr StringView PortSourceTwoVersionProperties =
    "{\"category\": \"Test\", \"deprecated\": true}";
constexpr uint64 PortSourceTwoVersionFirstDetail = 4;
constexpr uint64 PortSourceNoVersionFirstDetail = 2;
// 대입 칸 portDefaults 예약 거부의 detail이다(속성 하나 뒤 둘째 키).
constexpr uint64 PortSourceReservedDetail = 2;
constexpr StringView PortSourceInvalidTemplate =
    "Plume script source {Path} port default {Detail} is invalid: {Reason}";
constexpr StringView PortSourceScriptInvalidTemplate =
    "Plume script source {Path} is invalid: {Reason}";
// 할당 실패 시도 상한이다(끝내 성공해야 한다).
constexpr uint64 PortSourceAllocationAttempts = 20000;
// 시험 커브 값이다(키 둘 — 원본의 useLut 거짓, 기본값 대신 쓴 값).
constexpr float PortSourceKeyTime = 0.5f;
constexpr float PortSourceKeyValue = 3.0f;
constexpr float PortSourceChangedValue = 7.0f;
// 처음 가져오기 시험 에셋 id 하위 값이다(오류 시험은 원소마다 다른 id).
constexpr uint64 PortSourceAsset = 0x8e2a;
constexpr uint64 PortSourceErrorAsset = 0x8e2b00;

// 포트 Input 둘(CurvePort "Curve"·ColorCurvePort "Tint")과 맵 Input을 둔 모듈 그래프다.
struct PortSourceGraph {
    explicit PortSourceGraph(Allocator& allocator) noexcept
        : text(allocator), curveText(allocator), tintText(allocator), mapText(allocator),
          getText(allocator) {
    }

    String text;
    String curveText;
    String tintText;
    String mapText;
    String getText;
};

String PortSourceGuidText(Allocator& allocator, Guid id) noexcept {
    auto text = TryFormat(allocator, "{}", id);
    plume_compiler_test::Need(static_cast<bool>(text), "guid text failed");
    return text ? Move(text.Value()) : String(allocator);
}

// Particles.Age += Module.Accel × Engine.DeltaTime 모듈에 쓰지 않는 포트 Input 둘을 더한다.
void PortSourceMakeGraph(Allocator& allocator, PortSourceGraph& out) noexcept {
    plume_compiler_test::ScriptEnv env;
    plume_compiler_test::ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid curve = doc.Input("Curve", "CurvePort", PlumeInputUsage::Parameter);
    const Guid tint = doc.Input("Tint", "ColorCurvePort", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet(
        {{"Module.Accel", "float"}, {"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid mul = doc.Op("Numeric::Mul");
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::Module);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Module.Accel", mul, "A");
    doc.Connect(get, "Engine.DeltaTime", mul, "B");
    doc.Connect(get, "Particles.Age", add, "A");
    doc.Connect(mul, "Result", add, "B");
    doc.Connect(add, "Result", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");

    StringBuilder<> text(env.allocator);
    nodegraph::GraphTextContext context(env.allocator, env.names, env.objects,
                                        env.objects.OwnerAccess());
    plume_compiler_test::Need(
        nodegraph::WriteGraphDocumentJson(context, doc.document, nullptr, {}, text).IsOk(),
        "graph text failed");
    plume_compiler_test::Need(out.text.TryAssign(text.View()).IsOk(), "graph text copy failed");
    out.curveText = PortSourceGuidText(allocator, curve);
    out.tintText = PortSourceGuidText(allocator, tint);
    out.mapText = PortSourceGuidText(allocator, map);
    out.getText = PortSourceGuidText(allocator, get);
}

// portDefaults(JSON 글 — 비면 칸 없음)를 version에 둔 원본이다(앞 대입 칸 둘 포함 —
// versionProperties가 비면 version.properties 칸 없음).
String PortSource(Allocator& allocator, StringView graph, StringView portDefaults,
                  StringView versionProperties = PortSourceVersionProperties) noexcept {
    return SourceJoin(allocator,
                      {PortSourceHead, "\"properties\": ", PortSourceProperties,
                       ", \"version\": {\"id\": \"", PortSourceVersion, "\"",
                       versionProperties.IsEmpty() ? "" : ", \"properties\": ", versionProperties,
                       portDefaults.IsEmpty() ? "" : ", \"portDefaults\": ", portDefaults,
                       "}, \"graph\": ", graph, "}"});
}

// 원소 {"node": node, "class": portClass[, "properties": properties]} 글이다.
String PortSourceEntry(Allocator& allocator, StringView node, StringView portClass,
                       StringView properties = StringView()) noexcept {
    return SourceJoin(allocator,
                      {"{\"node\": \"", node, "\", \"class\": \"", portClass, "\"",
                       properties.IsEmpty() ? "" : ", \"properties\": ", properties, "}"});
}

// 원본 하나를 가져온다(importer·문맥·결과).
struct PortSourceRun {
    PortSourceRun(SourceEnv& env, StringView text, AssetId asset,
                  ObjectHandle existing = {}) noexcept
        : context(env.objects, env.roots, text, asset, existing), result(importer.Import(context)) {
    }

    PlumeScriptSourceImporter importer;
    SourceImportContext context;
    Result<void> result;
};

// 판 holder 아래 객체 수다(holder가 없으면 0, 찾기 실패면 시험 실패).
usize PortSourceHolderInners(SourceEnv& env, ObjectHandle version) noexcept {
    const ObjectAccessContext access = env.objects.OwnerAccess();
    auto holder = env.objects.FindChild(access, version, PlumePortDefaultHolderName);
    if (!holder) {
        CHECK(holder.Error() == ErrorCode::NotFound);
        return 0;
    }

    Array<ObjectHandle> inners(env.system);
    CHECK(env.objects.CollectInners(access, holder.Value(), InnerOrder::Direct, inners));
    return inners.Size();
}

// 판 holder다(없으면 null).
ObjectHandle PortSourceHolder(SourceEnv& env, ObjectHandle version) noexcept {
    auto holder =
        env.objects.FindChild(env.objects.OwnerAccess(), version, PlumePortDefaultHolderName);
    return holder ? holder.Value() : ObjectHandle{};
}

// 판 테이블의 원소 handle이다(index 밖이면 null).
ObjectHandle PortSourcePortAt(SourceEnv& env, ObjectHandle version, usize index) noexcept {
    ObjectHandle port{};
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        if (index < value.portDefaults.Size()) {
            port = value.portDefaults[index].port.Handle();
        }
    }));
    return port;
}

// 판 테이블의 원소 수다.
usize PortSourceTableSize(SourceEnv& env, ObjectHandle version) noexcept {
    usize size = 0;
    CHECK(env.With<PlumeScriptVersion>(
        version, [&](PlumeScriptVersion& value) noexcept { size = value.portDefaults.Size(); }));
    return size;
}

// 시험 커브 속성 글이다(useLut 거짓, 키 둘 — 두 번째 키 값은 value).
String PortSourceCurveProperties(Allocator& allocator, StringView value) noexcept {
    return SourceJoin(allocator,
                      {"{\"useLut\": false, \"curve\": {\"keys\": [{\"time\": 0, \"value\": 1}, "
                       "{\"time\": 0.5, \"value\": ",
                       value, "}]}}"});
}

// 원소 오류 로그 속성 글이다.
String PortSourceReason(Allocator& allocator, StringView detail, StringView reason) noexcept {
    return SourceJoin(allocator,
                      {"Path=Test.rplumescript;Detail=", detail, ";Reason=", reason, ";"});
}

} // namespace

// 양성: holder 아래 원소마다 class 객체를 만들고 속성을 리플렉션 JSON으로 대입하고 테이블에 원본
// 차례로 넣는다. properties를 생략한 원소는 클래스 기본값이다.
TEST(PlumeCook_ScriptSourcePortDefaults) {
    SourceEnv env;
    REQUIRE(env.ready);
    Allocator& a = env.system;
    PortSourceGraph graph(a);
    PortSourceMakeGraph(a, graph);
    const String curveProperties = PortSourceCurveProperties(a, "3");
    const String entries = SourceJoin(
        a, {"[",
            PortSourceEntry(a, graph.curveText.View(), "CurvePort", curveProperties.View()).View(),
            ", ", PortSourceEntry(a, graph.tintText.View(), "ColorCurvePort").View(), "]"});
    PortSourceRun run(env, PortSource(a, graph.text.View(), entries.View()).View(),
                      SourceAssetId(PortSourceAsset));
    REQUIRE(run.result);
    const ObjectHandle version = env.FirstVersion(run.context.output);
    REQUIRE(!version.IsNull());
    REQUIRE(PortSourceTableSize(env, version) == 2);
    CHECK(PortSourceHolderInners(env, version) == 2);
    const ObjectHandle holder = PortSourceHolder(env, version);
    REQUIRE(!holder.IsNull());
    CHECK(env.With<PlumePortDefaultObjects>(holder, [](PlumePortDefaultObjects&) noexcept {}));
    for (usize index = 0; index < 2; ++index) {
        auto outer =
            env.objects.GetOuter(env.objects.OwnerAccess(), PortSourcePortAt(env, version, index));
        CHECK(outer && outer.Value() == holder);
    }

    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        auto curve = TryParseGuid(graph.curveText.View());
        auto tint = TryParseGuid(graph.tintText.View());
        REQUIRE(curve && tint);
        CHECK(value.portDefaults[0].node == curve.Value());
        CHECK(value.portDefaults[1].node == tint.Value());
    }));

    const ObjectHandle curvePort = PortSourcePortAt(env, version, 0);
    CHECK(env.With<CurvePort>(curvePort, [&](CurvePort& port) noexcept {
        CHECK(!port.useLut);
        REQUIRE(port.curve.KeyCount() == 2);
        CHECK(port.curve.Keys()[1].time == PortSourceKeyTime);
        CHECK(port.curve.Keys()[1].value == PortSourceKeyValue);
    }));
    const ObjectHandle tintPort = PortSourcePortAt(env, version, 1);
    CHECK(env.With<ColorCurvePort>(tintPort, [&](ColorCurvePort& port) noexcept {
        CHECK(port.useLut);
        CHECK(port.redCurve.KeyCount() == 0);
    }));
}

// 다시 가져오기는 원본이 테이블을 전부 정한다: 원소를 바꾸면 새 객체(옛 객체는 Discard), 원소를
// 지우면 그 객체도 없고, 키를 없애면 빈 테이블·빈 holder다.
TEST(PlumeCook_ScriptSourcePortDefaultsReimport) {
    SourceEnv env;
    REQUIRE(env.ready);
    Allocator& a = env.system;
    PortSourceGraph graph(a);
    PortSourceMakeGraph(a, graph);
    const String curveProperties = PortSourceCurveProperties(a, "3");
    const String both = SourceJoin(
        a, {"[",
            PortSourceEntry(a, graph.curveText.View(), "CurvePort", curveProperties.View()).View(),
            ", ", PortSourceEntry(a, graph.tintText.View(), "ColorCurvePort").View(), "]"});
    PortSourceRun first(env, PortSource(a, graph.text.View(), both.View()).View(),
                        SourceAssetId(PortSourceAsset));
    REQUIRE(first.result);
    const ObjectHandle asset = first.context.output;
    const ObjectHandle version = env.FirstVersion(asset);
    const ObjectHandle oldCurve = PortSourcePortAt(env, version, 0);
    const ObjectHandle oldTint = PortSourcePortAt(env, version, 1);
    REQUIRE(!oldCurve.IsNull());
    REQUIRE(!oldTint.IsNull());

    // 원소 바꿈·지움: Curve 값만 바꾸고 Tint를 뺀다.
    const String changedProperties = PortSourceCurveProperties(a, "7");
    const String changed = SourceJoin(
        a,
        {"[",
         PortSourceEntry(a, graph.curveText.View(), "CurvePort", changedProperties.View()).View(),
         "]"});
    PortSourceRun second(env, PortSource(a, graph.text.View(), changed.View()).View(),
                         SourceAssetId(PortSourceAsset), asset);
    REQUIRE(second.result);
    CHECK(env.FirstVersion(asset) == version);
    REQUIRE(PortSourceTableSize(env, version) == 1);
    CHECK(PortSourceHolderInners(env, version) == 1);
    const ObjectHandle newCurve = PortSourcePortAt(env, version, 0);
    CHECK(!(newCurve == oldCurve));
    CHECK(!env.With<CurvePort>(oldCurve, [](CurvePort&) noexcept {}));
    CHECK(!env.With<ColorCurvePort>(oldTint, [](ColorCurvePort&) noexcept {}));
    CHECK(env.With<CurvePort>(newCurve, [&](CurvePort& port) noexcept {
        REQUIRE(port.curve.KeyCount() == 2);
        CHECK(port.curve.Keys()[1].value == PortSourceChangedValue);
    }));

    // 키 없앰: 빈 테이블, holder 아래 객체 없음.
    PortSourceRun third(env, PortSource(a, graph.text.View(), StringView()).View(),
                        SourceAssetId(PortSourceAsset), asset);
    REQUIRE(third.result);
    CHECK(PortSourceTableSize(env, version) == 0);
    CHECK(PortSourceHolderInners(env, version) == 0);
    CHECK(!env.With<CurvePort>(newCurve, [](CurvePort&) noexcept {}));

    // 실패한 다시 가져오기(둘째 원소가 Input이 아님)는 만든 객체를 지우고 빈 테이블로 남긴다
    // (제자리 갱신 — 06.12.13절).
    const String failing =
        SourceJoin(a, {"[", PortSourceEntry(a, graph.curveText.View(), "CurvePort").View(), ", ",
                       PortSourceEntry(a, graph.getText.View(), "CurvePort").View(), "]"});
    PortSourceRun fourth(env, PortSource(a, graph.text.View(), both.View()).View(),
                         SourceAssetId(PortSourceAsset), asset);
    REQUIRE(fourth.result);
    REQUIRE(PortSourceTableSize(env, version) == 2);
    PortSourceRun failed(env, PortSource(a, graph.text.View(), failing.View()).View(),
                         SourceAssetId(PortSourceAsset), asset);
    CHECK(!failed.result);
    CHECK(failed.context.failCode == AssetDiagnosticCode::InvalidSource);
    CHECK(failed.context.failDetail == PortSourceFirstDetail + 1);
    CHECK(PortSourceTableSize(env, version) == 0);
    CHECK(PortSourceHolderInners(env, version) == 0);
}

// 원소 오류마다 InvalidSource(InvalidArgument)이고 detail은 앞 대입 수 + 원소 번호다. 새 가져오기가
// 실패하면 만든 판도 포트도 남지 않는다.
TEST(PlumeCook_ScriptSourcePortDefaultErrors) {
    SourceEnv env;
    REQUIRE(env.ready);
    Allocator& a = env.system;
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSourceGraph graph(a);
    PortSourceMakeGraph(a, graph);
    uint64 asset = PortSourceErrorAsset;
    // entries가 detail로 거부되는가(만든 판이 남지 않는다).
    const auto rejects = [&](StringView entries, uint64 detail) noexcept {
        PortSourceRun run(env, PortSource(a, graph.text.View(), entries).View(),
                          SourceAssetId(++asset));
        const bool rejected = !run.result && run.result.Error() == ErrorCode::InvalidArgument &&
                              run.context.failCode == AssetDiagnosticCode::InvalidSource &&
                              run.context.failDetail == detail;
        CHECK(run.context.output.IsNull() || env.FirstVersion(run.context.output).IsNull());
        return rejected;
    };
    const StringView curve = graph.curveText.View();
    const uint64 first = PortSourceFirstDetail;

    // 배열이 아님(detail 0).
    CHECK(rejects("{}", PortSourceArrayDetail));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceArrayDetailText,
                                          "version.portDefaults must be an array")
                             .View()) == 1);

    // 원소 모양: 객체 아님·모르는 키.
    constexpr StringView shape = "an entry must be an object with node, class and properties";
    CHECK(rejects("[1]", first));
    CHECK(rejects(SourceJoin(a, {"[{\"node\": \"", curve,
                                 "\", \"class\": \"CurvePort\", "
                                 "\"extra\": 1}]"})
                      .View(),
                  first));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceFirstDetailText, shape).View()) == 2);

    // node가 Guid 아님·class가 글 아님·properties가 객체 아님.
    constexpr StringView fields = "node must be a guid, class a string and properties an object";
    CHECK(rejects("[{\"node\": \"not-a-guid\", \"class\": \"CurvePort\"}]", first));
    CHECK(rejects(SourceJoin(a, {"[{\"node\": \"", curve, "\", \"class\": 1}]"}).View(), first));
    CHECK(rejects(SourceJoin(a, {"[{\"node\": \"", curve,
                                 "\", \"class\": \"CurvePort\", \"properties\": 1}]"})
                      .View(),
                  first));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceFirstDetailText, fields).View()) == 3);

    // 모르는 class·포트가 아닌 class.
    CHECK(rejects(SourceJoin(a, {"[", PortSourceEntry(a, curve, "NoSuchPort").View(), "]"}).View(),
                  first));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceFirstDetailText, "the class is not a known type")
                  .View()) == 1);
    CHECK(rejects(SourceJoin(a, {"[", PortSourceEntry(a, curve, "float").View(), "]"}).View(),
                  first));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceFirstDetailText, "the class is not a data port class")
                  .View()) == 1);

    // 같은 노드 두 번(둘째 원소).
    CHECK(rejects(SourceJoin(a, {"[", PortSourceEntry(a, curve, "CurvePort").View(), ", ",
                                 PortSourceEntry(a, curve, "CurvePort").View(), "]"})
                      .View(),
                  first + 1));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceSecondDetailText, "the node has an earlier entry")
                  .View()) == 1);

    // lut 키(대소문자 무시)·대입 실패(모르는 칸).
    CHECK(rejects(
        SourceJoin(a, {"[", PortSourceEntry(a, curve, "CurvePort", "{\"LUT\": {}}").View(), "]"})
            .View(),
        first));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceFirstDetailText,
                                          "lut is derived data and cannot be written")
                             .View()) == 1);
    CHECK(rejects(
        SourceJoin(
            a, {"[", PortSourceEntry(a, curve, "CurvePort", "{\"noSuchField\": 1}").View(), "]"})
            .View(),
        first));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceFirstDetailText, "a property does not apply").View()) ==
          1);

    // 대입 실패: 종류 다름(useLut에 글·중첩된 키 time에 글 — Prepare에서 거부)·구조체 검증 hook(키
    // 시간이 거꾸로 — Publish에서 거부). 모두 원본 오류다.
    CHECK(rejects(
        SourceJoin(a,
                   {"[", PortSourceEntry(a, curve, "CurvePort", "{\"useLut\": \"x\"}").View(), "]"})
            .View(),
        first));
    CHECK(rejects(SourceJoin(a, {"[",
                                 PortSourceEntry(a, curve, "CurvePort",
                                                 "{\"curve\": {\"keys\": [{\"time\": \"x\"}]}}")
                                     .View(),
                                 "]"})
                      .View(),
                  first));
    CHECK(rejects(
        SourceJoin(a, {"[",
                       PortSourceEntry(a, curve, "CurvePort",
                                       "{\"curve\": {\"keys\": [{\"time\": 1}, {\"time\": 0}]}}")
                           .View(),
                       "]"})
            .View(),
        first));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceFirstDetailText, "a property does not apply").View()) ==
          4);

    // detail은 앞 대입 수의 합이다: 버전 속성 둘이면 4, 버전 속성을 생략하면 2다.
    const String unknown =
        SourceJoin(a, {"[", PortSourceEntry(a, curve, "NoSuchPort").View(), "]"});
    const auto rejectsWith = [&](StringView versionProperties, uint64 detail) noexcept {
        PortSourceRun run(
            env, PortSource(a, graph.text.View(), unknown.View(), versionProperties).View(),
            SourceAssetId(++asset));
        return !run.result && run.context.failCode == AssetDiagnosticCode::InvalidSource &&
               run.context.failDetail == detail;
    };
    CHECK(rejectsWith(PortSourceTwoVersionProperties, PortSourceTwoVersionFirstDetail));
    CHECK(rejectsWith(StringView(), PortSourceNoVersionFirstDetail));

    // 테이블 진단: Input 아님·없는 노드·포트 타입 아닌 Input·class 다름(첫 진단 원소의 detail).
    CHECK(rejects(SourceJoin(a, {"[", PortSourceEntry(a, curve, "CurvePort").View(), ", ",
                                 PortSourceEntry(a, graph.getText.View(), "CurvePort").View(), "]"})
                      .View(),
                  first + 1));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceSecondDetailText, "the node is not an input node")
                  .View()) == 1);
    CHECK(rejects(
        SourceJoin(
            a, {"[", PortSourceEntry(a, "0f0e0d0c-0b0a-4908-8706-050403020100", "CurvePort").View(),
                "]"})
            .View(),
        first));
    CHECK(logs.CountWith(
              LogLevel::Error, PortSourceInvalidTemplate,
              PortSourceReason(a, PortSourceFirstDetailText, "the graph has no node with this id")
                  .View()) == 1);
    CHECK(rejects(
        SourceJoin(a, {"[", PortSourceEntry(a, graph.mapText.View(), "CurvePort").View(), "]"})
            .View(),
        first));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceFirstDetailText,
                                          "the input type is not a registered port type")
                             .View()) == 1);
    CHECK(rejects(
        SourceJoin(a, {"[", PortSourceEntry(a, curve, "ColorCurvePort").View(), "]"}).View(),
        first));
    CHECK(logs.CountWith(LogLevel::Error, PortSourceInvalidTemplate,
                         PortSourceReason(a, PortSourceFirstDetailText,
                                          "the port class does not match the input type")
                             .View()) == 1);

    // 대입 칸의 portDefaults는 예약이다(detail = 그 키 번호 — 속성 하나 뒤 둘째).
    PortSourceRun reserved(
        env,
        PortSource(a, graph.text.View(), StringView(), "{\"portDefaults[0].node\": \"x\"}").View(),
        SourceAssetId(++asset));
    CHECK(!reserved.result);
    CHECK(reserved.context.failCode == AssetDiagnosticCode::InvalidSource);
    CHECK(reserved.context.failDetail == PortSourceReservedDetail);
    CHECK(logs.CountWith(LogLevel::Error, PortSourceScriptInvalidTemplate,
                         "Path=Test.rplumescript;Reason=a property is reserved;") == 1);
}

// 할당 실패는 OutOfMemory이고 진단을 남기지 않는다(어느 시도에서 실패해도 — 끝내 성공한다). 새
// 가져오기는 판도 포트도 남기지 않는다. 판을 남기는 다시 가져오기는 포트 차례 전 실패면 옛 테이블·
// 객체가 그대로이고, 그 뒤 실패면 빈 테이블·빈 holder다(9.11.8절).
TEST(PlumeCook_ScriptSourcePortDefaultAllocationFailure) {
    SourceEnv env;
    REQUIRE(env.ready);
    Allocator& a = env.system;
    PortSourceGraph graph(a);
    PortSourceMakeGraph(a, graph);
    const String curveProperties = PortSourceCurveProperties(a, "3");
    const String both = SourceJoin(
        a, {"[",
            PortSourceEntry(a, graph.curveText.View(), "CurvePort", curveProperties.View()).View(),
            ", ", PortSourceEntry(a, graph.tintText.View(), "ColorCurvePort").View(), "]"});
    const String text = PortSource(a, graph.text.View(), both.View());
    usize failures = 0;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= PortSourceAllocationAttempts && !succeeded; ++attempt) {
        env.failing.FailOnAttempt(attempt);
        PortSourceRun run(env, text.View(), SourceAssetId(attempt));
        env.failing.DisableFailure();
        if (run.result) {
            succeeded = true;
            const ObjectHandle version = env.FirstVersion(run.context.output);
            CHECK(PortSourceTableSize(env, version) == 2);
            CHECK(PortSourceHolderInners(env, version) == 2);
        } else {
            ++failures;
            CHECK(run.result.Error() == ErrorCode::OutOfMemory);
            CHECK(run.context.failCode == AssetDiagnosticCode::None);
            CHECK(run.context.output.IsNull() || env.FirstVersion(run.context.output).IsNull());
        }
    }

    CHECK(succeeded && failures > 0);

    // 같은 version.id 다시 가져오기(판을 남김 — 값을 바꾸고 Tint를 뺌).
    const String changedProperties = PortSourceCurveProperties(a, "7");
    const String changed =
        PortSource(a, graph.text.View(),
                   SourceJoin(a, {"[",
                                  PortSourceEntry(a, graph.curveText.View(), "CurvePort",
                                                  changedProperties.View())
                                      .View(),
                                  "]"})
                       .View());
    failures = 0;
    succeeded = false;
    for (uint64 attempt = 1; attempt <= PortSourceAllocationAttempts && !succeeded; ++attempt) {
        const AssetId id = SourceAssetId(PortSourceAllocationAttempts + attempt);
        PortSourceRun first(env, text.View(), id);
        REQUIRE(first.result);
        const ObjectHandle asset = first.context.output;
        const ObjectHandle version = env.FirstVersion(asset);
        const ObjectHandle oldCurve = PortSourcePortAt(env, version, 0);
        env.failing.FailOnAttempt(attempt);
        PortSourceRun run(env, changed.View(), id, asset);
        env.failing.DisableFailure();
        CHECK(env.FirstVersion(asset) == version);
        const usize table = PortSourceTableSize(env, version);
        const usize inners = PortSourceHolderInners(env, version);
        if (run.result) {
            succeeded = true;
            CHECK(table == 1);
            CHECK(inners == 1);
            CHECK(!(PortSourcePortAt(env, version, 0) == oldCurve));
        } else {
            ++failures;
            CHECK(run.result.Error() == ErrorCode::OutOfMemory);
            CHECK(run.context.failCode == AssetDiagnosticCode::None);
            const bool untouched =
                table == 2 && inners == 2 && PortSourcePortAt(env, version, 0) == oldCurve;
            const bool emptied = table == 0 && inners == 0;
            CHECK(untouched || emptied);
        }
    }

    CHECK(succeeded && failures > 0);
}

} // namespace rocks::plume_cook_test

#endif
