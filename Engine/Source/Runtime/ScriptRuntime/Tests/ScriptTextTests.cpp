#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CultureTag.h>
#include <Localization/CodeTextId.h>
#include <Localization/Catalog.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5b3b 시험이다(Docs/Design/ScriptRuntime/19-EI5b.ko.md 23.2절 b-D5–b-D8): 내장
// `Loc` 공급자(원문 언어 해석 결과 — 인자 없음·정수·부호 없는 정수·실수·string·Text·null Text·중첩·
// plural, 번역은 키 id), 같은 키·원문의 패턴 공유, 손상 글자·인자 표의 링크 거부 사유, `Text.Find`
// (스크립트 키·C++ 키·등록부 키·없는 키·키 문법 밖), 대소문자 바꾸기(23.15절 — 언어 규칙·`Loc`
// 인자·빈 문구·거듭 부르기), Text 버퍼의 해제(host 값 장부).
using namespace rocks;
using namespace rocks::test::script_runtime;
namespace script_text_tests_file {

namespace {

struct Thing final : Object {};

constexpr TypeId ThingType{0x5354585400000000, 1};

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Thing", "id": "53545854000000000000000000000001", "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(fn Plain(): Text {
    return Loc("ScriptText.Title", "Title");
}

fn Count(n: int): Text {
    return Loc("ScriptText.Count", "{Count, plural, one {# item} other {# items}}", Count: n,
               Note: "Inventory counter.", MaxChars: 20);
}

fn Mixed(hp: int32, max: uint8, ratio: float, who: string, item: Text): Text {
    return Loc("ScriptText.Mixed", "HP {Hp}/{Max} {Ratio} {Who} [{Item}]", Hp: hp, Max: max,
               Ratio: ratio, Who: who, Item: item);
}

fn Nested(n: int): Text {
    return Loc("ScriptText.Nested", "<{Inner}>", Inner: Count(n));
}

fn Again(): Text {
    return Loc("ScriptText.Title", "Title");
}

fn Pick(who: string): Text {
    return Loc("ScriptText.Pick", "{Who, select, kim {Kim!} other {someone}}", Who: who);
}

fn Find(key: string): Text? {
    return Text.Find(key);
}

fn Pass(t: Text): Text {
    return t;
}
)";

constexpr StringView CaseProgram = R"(fn Upper(t: Text): Text {
    return t.ToUpper();
}

fn Lower(t: Text): Text {
    return t.ToLower();
}

fn Heading(): Text {
    return Loc("ScriptText.Title", "Title").ToUpper();
}

fn Line(): Text {
    return Loc("ScriptText.Line", "<{Inner}>", Inner: Heading());
}

fn Repeated(t: Text, times: int): Text {
    var shown = t;
    for (step in 0..<times) {
        shown = shown.ToUpper();
    }

    return shown;
}
)";

// runtime 하나다. 실패한 REQUIRE로 빠져나가도 runtime 소멸 전에 instance를 뗀다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registered(RegisterThing(types)),
          registry(allocator, types, {0x5458, 1}), compiled(allocator),
          runtime(allocator, registry, registry.OwnerAccess()), detach{runtime.Session()} {
    }

    struct DetachAtExit {
        sparks::VmSession& session;

        ~DetachAtExit() {
            session.DetachAll();
        }
    };

    static bool RegisterThing(TypeRegistry& types) noexcept {
        return types
            .Register(TypeSchema{ThingType, 1, {}, {"Thing", 5}}, MakeRuntimeTypeOps<Thing>())
            .IsOk();
    }

    TypeRegistry types;
    bool registered;
    ObjectRegistry registry;
    Compiled compiled;
    ScriptRuntime runtime;
    DetachAtExit detach;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;

    bool Add(StringView program, StringBuilderBase& reason) noexcept {
        module = compiled.Build(Schema, program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto added = runtime.AddModule(*module, reason);
        linked = added ? added.Value() : nullptr;
        return linked != nullptr;
    }

    sparks::VmExecution& Execution() noexcept {
        return runtime.Session().Execution();
    }

    // name(scalars·buffers)을 불러 반환 Text를 context(없으면 원문 언어)로 푼다(null은 "<none>").
    // 부르기 실패는 "<fail>", 풀기 실패는 "<unresolved>"다.
    String Resolved(Allocator& allocator, StringView name, Span<const uint64> scalars = {},
                    Span<sparks::VmBuffer* const> buffers = {},
                    const TextContextSnapshot* context = nullptr) noexcept {
        String out(allocator);
        auto called = runtime.Session().CallFunction(*linked, FunctionNamed(*module, name), scalars,
                                                     {}, buffers);
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned ||
            Execution().ReturnedBuffers().Size() != 1) {
            static_cast<void>(out.TryAssign("<fail>"));
            return out;
        }

        const Text* text = nullptr;
        if (!ScriptHost::TextOfBuffer(Execution().ReturnedBuffers()[0], text)) {
            static_cast<void>(out.TryAssign("<kind>"));
        } else if (text == nullptr) {
            static_cast<void>(out.TryAssign("<none>"));
        } else if (auto resolved = ResolveText(
                       *text, context != nullptr ? *context : TextContextSnapshot::Source());
                   resolved) {
            static_cast<void>(out.TryAssign(resolved.Value().value.View()));
        } else {
            static_cast<void>(out.TryAssign("<unresolved>"));
        }

        Execution().ReleaseReturned();
        return out;
    }
};

uint64 Bits(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

struct RegistryScope {
    ~RegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

} // namespace

// `Loc`의 원문 언어 결과: 인자 없음·plural·정수 셋·실수·string·Text·중첩·select, 같은 키·원문의
// 패턴 공유(묶음 둘, 패턴 하나). Text 버퍼는 반환을 놓으면 모두 풀린다.
TEST(ScriptText_LocFormatsInTheSourceLanguage) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    StringBuilder<256> reason(allocator);
    if (!scene.Add(Program, reason)) {
        FailWith("link", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    // 같은 키·원문(Plain·Again)은 패턴 하나다.
    CHECK(scene.runtime.Host().LocPatternCount() == 5);
    CHECK(scene.Resolved(allocator, "Plain").View() == StringView("Title"));
    CHECK(scene.Resolved(allocator, "Again").View() == StringView("Title"));
    const uint64 one[] = {1};
    const uint64 three[] = {3};
    CHECK(scene.Resolved(allocator, "Count", one).View() == StringView("1 item"));
    CHECK(scene.Resolved(allocator, "Count", three).View() == StringView("3 items"));
    CHECK(scene.Resolved(allocator, "Nested", three).View() == StringView("<3 items>"));

    auto who = scene.Execution().NewString("Lee");
    REQUIRE(who);
    const Text item = Text::FromValue("Sword");
    auto itemBuffer = scene.runtime.Host().TextBufferOf(scene.Execution(), item);
    REQUIRE(itemBuffer);
    REQUIRE(itemBuffer.Value() != nullptr);
    const uint64 mixed[] = {static_cast<uint64>(int64(-5)), 200, Bits(0.5)};
    sparks::VmBuffer* const strings[] = {who.Value(), itemBuffer.Value()};
    CHECK(scene.Resolved(allocator, "Mixed", mixed, strings).View() ==
          StringView("HP -5/200 0.5 Lee [Sword]"));
    // null Text 인자는 보일 글자 없는 값이다.
    sparks::VmBuffer* const noItem[] = {who.Value(), nullptr};
    CHECK(scene.Resolved(allocator, "Mixed", mixed, noItem).View() ==
          StringView("HP -5/200 0.5 Lee []"));
    scene.Execution().Release(who.Value());
    scene.Execution().Release(itemBuffer.Value());

    auto kim = scene.Execution().NewString("kim");
    REQUIRE(kim);
    sparks::VmBuffer* const pick[] = {kim.Value()};
    CHECK(scene.Resolved(allocator, "Pick", {}, pick).View() == StringView("Kim!"));
    scene.Execution().Release(kim.Value());
    // 빈 Text 인자를 그대로 돌려주면 없음(null)이다.
    sparks::VmBuffer* const none[] = {nullptr};
    CHECK(scene.Resolved(allocator, "Pass", {}, none).View() == StringView("<none>"));
    CHECK(scene.Execution().LiveTexts() == 0);
    CHECK(scene.Execution().LiveBuffers() == 0);
}

// 번역은 코드 문구와 같은 키 id·원문 revision으로 찾는다(스크립트 `Loc`도 코드 문구다).
TEST(ScriptText_LocTranslatesByKeyId) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    auto called = scene.runtime.Session().CallFunction(
        *scene.linked, FunctionNamed(*scene.module, "Plain"), {}, {}, {});
    REQUIRE(called);
    const Text* text = nullptr;
    REQUIRE(ScriptHost::TextOfBuffer(scene.Execution().ReturnedBuffers()[0], text));
    REQUIRE(text != nullptr);
    TextPersistentView view;
    REQUIRE(text->TryGetPersistentForm(view));
    CHECK(view.form == TextPersistentForm::CodeLiteral);
    CHECK(view.key == StringView("ScriptText.Title"));
    const CatalogEntry translation[] = {
        {CodeKeyTextId("ScriptText.Title"), CodeTextSourceRevision("Title"), "Titel"}};
    auto catalog = CatalogSnapshot::Create("de", 1, {translation, 1});
    REQUIRE(catalog);
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(context);
    auto german = ResolveText(*text, context.Value());
    REQUIRE(german);
    CHECK(german.Value().value.View() == StringView("Titel"));
    scene.Execution().ReleaseReturned();
}

// `Text.Find`: 스크립트 `Loc` 표(링크한 키) → C++ `Loc`(intern) → 등록부, 없는 키·키 문법 밖은
// 없음.
TEST(ScriptText_FindLooksUpScriptThenCodeTexts) {
    SystemAllocator allocator;
    RegistryScope registryScope;
    const CodeTextSource entries[] = {{"ScriptText.Registered", "From the registry"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const Text code = Loc("ScriptText.Cpp", "From C++");
    Scene scene(allocator);
    REQUIRE(scene.registered);
    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    struct Case {
        StringView key;
        StringView expected;
    };
    const Case cases[] = {
        {"ScriptText.Title", "Title"},
        {"ScriptText.Cpp", "From C++"},
        {"ScriptText.Registered", "From the registry"},
        {"ScriptText.Missing", "<none>"},
        {"bad key!", "<none>"},
        {"", "<none>"},
    };
    for (const Case& entry : cases) {
        auto key = scene.Execution().NewString(entry.key);
        REQUIRE(key);
        sparks::VmBuffer* const arguments[] = {key.Value()};
        const String got = scene.Resolved(allocator, "Find", {}, arguments);
        scene.Execution().Release(key.Value());
        if (got.View() != entry.expected) {
            FailWith("Text.Find", got.View());
        }

        CHECK(got.View() == entry.expected);
    }

    CHECK(scene.Execution().LiveTexts() == 0);
}

// 손상된 bytecode의 `Loc`(글자·인자 표)은 링크가 원인과 함께 거부한다(b-D7 — Format의 Fatal에 닿지
// 않는다). host Bind를 바로 부른다.
TEST(ScriptText_BindRefusesBrokenLiterals) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    struct Case {
        StringView literal;
        StringView arguments;
        StringView fragment;
    };
    const Case cases[] = {
        {"NoSource", "", "has no source text"},
        {"Bad..Key\nText", "", "breaks the key rule"},
        {"A.B\n{Count", "", "format error at byte"},
        {"A.B\n", "", "breaks the localization rules"},
        {"A.B\n{Count}", "", "'Count' of 'A.B' is not given"},
        {"A.B\nPlain", "Count=si64", "'Count' is not in the source text"},
        {"A.B\n{Count, plural, one {#} other {#}}", "Count=bs", "does not fit its place"},
        {"A.B\n{Who, select, a {A} other {B}}", "Who=sf64", "does not fit its place"},
        {"A.B\n{Count}", "Count=si64;Count=si64", "is given twice"},
        {"A.B\n{Count}", "Count=rx", "is malformed"},
        {"A.B\n{Count}", "Count=s", "is malformed"},
        {"A.B\n{Count}", "=si64", "is malformed"},
    };
    for (const Case& entry : cases) {
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::Literal;
        request.name = "Text";
        request.literal = entry.literal;
        request.namedArguments = entry.arguments;
        StringBuilder<256> reason(allocator);
        auto bound = scene.runtime.Host().Bind(request, reason);
        CHECK(!bound);
        const bool found = reason.View().Find(entry.fragment, StringComparison::CaseSensitive) !=
                           StringView::NotFound;
        if (!found) {
            FailWith("reason", reason.View());
        }

        CHECK(found);
    }

    CHECK(scene.runtime.Host().LocPatternCount() == 0);
}

// `text.ToUpper()`·`ToLower()`: 글자로 굳히지 않는다. 같은 값을 다른 언어로 풀면 그 언어의
// 규칙이고, 번역이 있으면 번역을 바꾼다. `Loc`의 인자가 되고 빈 문구는 빈 문구다. 거듭 부른 문구도
// 한도까지 풀리며, 한도를 넘어도 버퍼는 모두 풀린다.
TEST(ScriptText_CaseMappingFollowsTheLanguage) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    StringBuilder<256> reason(allocator);
    if (!scene.Add(CaseProgram, reason)) {
        FailWith("link", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    const Text title = Text::FromValue("Title");
    auto buffer = scene.runtime.Host().TextBufferOf(scene.Execution(), title);
    REQUIRE(buffer);
    REQUIRE(buffer.Value() != nullptr);
    sparks::VmBuffer* const given[] = {buffer.Value()};
    CHECK(scene.Resolved(allocator, "Upper", {}, given).View() == StringView("TITLE"));
    CHECK(scene.Resolved(allocator, "Lower", {}, given).View() == StringView("title"));
    CHECK(scene.Resolved(allocator, "Heading").View() == StringView("TITLE"));
    CHECK(scene.Resolved(allocator, "Line").View() == StringView("<TITLE>"));

    // 터키어: i의 대문자는 İ이고, 번역이 있는 문구는 번역을 바꾼다.
    const CatalogEntry translation[] = {
        {CodeKeyTextId("ScriptText.Title"), CodeTextSourceRevision("Title"), "Bilgi"}};
    auto catalog = CatalogSnapshot::Create("tr", 1, {translation, 1});
    REQUIRE(catalog);
    auto turkish = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(turkish);
    CHECK(scene.Resolved(allocator, "Upper", {}, given, &turkish.Value()).View() ==
          StringView("T\xC4\xB0TLE"));
    CHECK(scene.Resolved(allocator, "Heading", {}, {}, &turkish.Value()).View() ==
          StringView("B\xC4\xB0LG\xC4\xB0"));

    // 빈 문구(null)는 fault가 아니라 빈 문구다.
    sparks::VmBuffer* const none[] = {nullptr};
    CHECK(scene.Resolved(allocator, "Upper", {}, none).View() == StringView("<none>"));
    CHECK(scene.Resolved(allocator, "Lower", {}, none).View() == StringView("<none>"));

    const uint64 few[] = {20};
    const uint64 many[] = {2000};
    CHECK(scene.Resolved(allocator, "Repeated", few, given).View() == StringView("TITLE"));
    CHECK(scene.Resolved(allocator, "Repeated", many, given).View() == StringView("<unresolved>"));
    scene.Execution().Release(buffer.Value());
    CHECK(scene.Execution().LiveTexts() == 0);
    CHECK(scene.Execution().LiveBuffers() == 0);
}

// 서술자가 다른 Text 함수는 링크가 거부한다(바이트코드를 믿지 않는다).
TEST(ScriptText_CaseFunctionsRefuseOtherShapes) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    struct Case {
        StringView name;
        StringView descriptor;
        bool accepted;
    };
    const Case cases[] = {
        {"Text.ToUpper", "zb1>zb1", true}, {"Text.ToLower", "zb1>zb1", true},
        {"Text.Find", "s>?<zb1>", true},   {"Text.ToUpper", "s>s", false},
        {"Text.ToLower", "zb1>s", false},  {"Text.ToUpper", "s>?<zb1>", false},
        {"Text.Find", "zb1>zb1", false},
    };
    for (const Case& entry : cases) {
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::LanguageFunction;
        request.name = entry.name;
        request.descriptor = entry.descriptor;
        StringBuilder<256> reason(allocator);
        const bool bound = static_cast<bool>(scene.runtime.Host().Bind(request, reason));
        if (bound != entry.accepted) {
            FailWith("descriptor", entry.descriptor);
        }

        CHECK(bound == entry.accepted);
        const bool explained =
            reason.View().Find("unknown Text function shape", StringComparison::CaseSensitive) !=
            StringView::NotFound;
        CHECK(explained == !entry.accepted);
    }
}

} // namespace script_text_tests_file
