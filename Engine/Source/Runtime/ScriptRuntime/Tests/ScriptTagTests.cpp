#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5a1 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절): 내장 Tag 리터럴·
// redirect·이름 표기, `Tag.Find`, `TagSet`의 UE 의미(부모 포함 Has, 빈 집합 규칙, 정확히 같은 것만
// Remove, 비면 null), 링크 거부 사유(모르는 태그·사전 없음·공급자 없는 리터럴·등록 안 된 언어
// 함수), 공급자·언어 함수 등록 규칙과 시험 공급자 호출, 초기값 캡처의 host 언어 함수 거부.
using namespace rocks;
using namespace rocks::test::script_runtime;
namespace script_tag_tests_file {

namespace {

constexpr StringView TagSource = R"({
  tags: [
    { name: "Character.Enemy.Boss" },
    { name: "Character.Player" },
    { name: "Item.Key" },
  ],
  redirects: [ { from: "Old.Boss", to: "Character.Enemy.Boss" } ],
})";

// 클래스 기반 타입(초기값 캡처 시험의 Sparks 클래스가 파생한다)이다.
struct Thing final : Object {};

constexpr TypeId ThingType{0x5354414700000000, 1};

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Thing", "id": "53544147000000000000000000000001", "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(fn Literal(): string {
    let tag = Tag("Character.Enemy.Boss");
    return "${tag}";
}

fn Redirected(): bool {
    return Tag("Old.Boss") == Tag("Character.Enemy.Boss");
}

fn FindKnown(): string {
    if (let tag = Tag.Find("Old.Boss")) {
        return "${tag}";
    }

    return "-";
}

fn FindMissing(): string {
    if (let tag = Tag.Find("No.Such")) {
        return "${tag}";
    }

    return "-";
}

fn FindInvalid(): string {
    if (let tag = Tag.Find("bad name!")) {
        return "${tag}";
    }

    return "-";
}

fn Digit(value: bool): int {
    if (value) {
        return 1;
    }

    return 0;
}

fn Sets(): int {
    var set = TagSet();
    set.Add(Tag("Character.Enemy.Boss"));
    set.Add(Tag("Item.Key"));
    set.Add(Tag("Item.Key"));
    var parents = TagSet();
    parents.Add(Tag("Character.Enemy"));
    let empty = TagSet();
    var r = 1;
    r = r * 10 + Digit(set.Has(Tag("Character.Enemy")));
    r = r * 10 + Digit(set.Has(Tag("Character.Enemy.Boss")));
    r = r * 10 + Digit(parents.Has(Tag("Character.Enemy.Boss")));
    r = r * 10 + Digit(set.HasAny(parents));
    r = r * 10 + Digit(set.HasAll(parents));
    r = r * 10 + Digit(set.HasAny(empty));
    r = r * 10 + Digit(set.HasAll(empty));
    r = r * 10 + Digit(parents.HasAll(set));
    set.Remove(Tag("Character.Enemy"));
    r = r * 10 + Digit(set.Has(Tag("Character.Enemy.Boss")));
    set.Remove(Tag("Character.Enemy.Boss"));
    r = r * 10 + Digit(set.Has(Tag("Character.Enemy")));
    set.Remove(Tag("Item.Key"));
    r = r * 10 + Digit(set.HasAll(empty));
    return r;
}

fn Pair(): TagSet {
    var set = TagSet();
    set.Add(Tag("Item.Key"));
    set.Add(Tag("Character.Player"));
    return set;
}

fn Emptied(): TagSet {
    var set = TagSet();
    set.Add(Tag("Item.Key"));
    set.Remove(Tag("Item.Key"));
    return set;
}

class Holder : Thing {
    var Found = false;
}

// Holder의 `$init` 자리에 넣는 손 bytecode 모사다(SL 필드 초기값은 상수식이라 host 언어 함수를
// 부를 수 없다 — ScriptSessionCaptureTests와 같은 방법).
fn FindInit(owner: Thing?) {
    if (Tag.Find("Item.Key") == null && owner == null) {
        return;
    }
}
)";

// Sets()의 기대 값: 1 뒤 부모 포함 Has 1, 같은 것 1, 하위는 부모 집합에 없음 0, HasAny 1, HasAll 1,
// 빈 HasAny 0, 빈 HasAll 1, 부모 집합 HasAll 0, 부모 이름 Remove는 그대로 1, 뺀 뒤 0, null
// HasAll 1.
constexpr int64 ExpectedSets = 111011010101;

bool BuildDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "Script.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

uint64 Number(const tags::TagDictionary& dictionary, StringView name) noexcept {
    return ScriptTagNumberBase + dictionary.Find(name).value;
}

// 태그 사전과 runtime 하나다. 실패한 REQUIRE로 빠져나가도 runtime 소멸 전에 instance를 뗀다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registered(RegisterThing(types)),
          registry(allocator, types, {0x5447, 1}), dictionary(allocator), compiled(allocator),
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
    tags::TagDictionary dictionary;
    Compiled compiled;
    ScriptRuntime runtime;
    DetachAtExit detach;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;

    // program을 컴파일해 더한다. 실패하면 reason에 링크 사유를 남긴다.
    bool Add(StringView program, StringBuilderBase& reason) noexcept {
        module = compiled.Build(Schema, program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto added = runtime.AddModule(*module, reason);
        linked = added ? added.Value() : nullptr;
        return linked != nullptr;
    }

    Result<sparks::VmCallResult> Call(StringView name) noexcept {
        return runtime.Session().CallFunction(*linked, FunctionNamed(*module, name), {}, {}, {});
    }

    sparks::VmExecution& Execution() noexcept {
        return runtime.Session().Execution();
    }

    StringView ReturnedText() noexcept {
        return sparks::VmStringOf(Execution().ReturnedBuffers()[0]);
    }
};

bool Returned(const Result<sparks::VmCallResult>& called) noexcept {
    return called && called.Value().outcome == sparks::VmOutcome::Returned;
}

// 시험 공급자: `Action(...)` 리터럴(InputAction — Ref 1 slot, 값은 null)과 `CVars.Find`(
// 아님 — 결과는 없음)다.
struct TestProviders {
    uint32 literalBinds = 0;
    uint32 literalMakes = 0;
    uint32 functionBinds = 0;
    uint32 functionCalls = 0;
    char text[32] = {};

    static Result<ScriptLiteralValue> BindAction(void* context, const ScriptLiteralRequest& request,
                                                 StringBuilderBase& reason) noexcept {
        auto& self = *static_cast<TestProviders*>(context);
        ++self.literalBinds;
        if (request.type != "InputAction" || request.text.ByteCount() >= sizeof(self.text)) {
            reason.Append("unexpected action literal");
            return Result<ScriptLiteralValue>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize at = 0; at < request.text.ByteCount(); ++at) {
            self.text[at] = request.text.Data()[at];
        }

        ScriptLiteralValue value;
        value.value = 42;
        value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
        value.slots = 1;
        return Result<ScriptLiteralValue>::Success(value);
    }

    static sparks::VmFaultKind MakeAction(void* context, uint64 value,
                                          sparks::VmHostCall& call) noexcept {
        auto& self = *static_cast<TestProviders*>(context);
        if (value != 42 || call.Refs().Size() < 1) {
            return sparks::VmFaultKind::ContractViolation;
        }

        ++self.literalMakes;
        call.Refs()[0] = 0;
        return sparks::VmFaultKind::None;
    }

    static Result<uint64> BindFind(void* context, StringView name, StringView, TypeId,
                                   StringBuilderBase& reason) noexcept {
        auto& self = *static_cast<TestProviders*>(context);
        ++self.functionBinds;
        if (name != "CVars.Find<int>") {
            reason.Append("unexpected function");
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<uint64>::Success(7);
    }

    static sparks::VmFaultKind CallFind(void* context, uint64 value,
                                        sparks::VmHostCall& call) noexcept {
        auto& self = *static_cast<TestProviders*>(context);
        if (value != 7 || call.Refs().Size() < 1) {
            return sparks::VmFaultKind::ContractViolation;
        }

        ++self.functionCalls;
        call.Refs()[0] = 0; // 없음
        return sparks::VmFaultKind::None;
    }
};

constexpr StringView ProviderProgram = R"(fn Jump(): bool {
    _ = Action("Jump");
    return true;
}

fn Probe(): bool {
    return CVars.Find<int>("r.Test") == null;
}
)";

} // namespace

// Tag 리터럴·redirect·이름 표기와 `Tag.Find`(있음·redirect·없음·이름 규칙 위반).
TEST(ScriptTag_LiteralsFindAndNames) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    REQUIRE(BuildDictionary(allocator, scene.dictionary));
    REQUIRE(scene.runtime.SetTagDictionary(&scene.dictionary));
    StringBuilder<256> reason(allocator);
    const bool added = scene.Add(Program, reason);
    if (!added) {
        FailWith("link", reason.View());
    }

    REQUIRE(added);
    REQUIRE(Returned(scene.Call("Literal")));
    CHECK(scene.ReturnedText() == "Character.Enemy.Boss");
    REQUIRE(Returned(scene.Call("Redirected")));
    CHECK(scene.Execution().ReturnedSlots()[0] == 1);
    REQUIRE(Returned(scene.Call("FindKnown")));
    CHECK(scene.ReturnedText() == "Character.Enemy.Boss");
    REQUIRE(Returned(scene.Call("FindMissing")));
    CHECK(scene.ReturnedText() == "-");
    REQUIRE(Returned(scene.Call("FindInvalid")));
    CHECK(scene.ReturnedText() == "-");
    scene.Execution().ReleaseReturned();
}

// TagSet: 부모 포함 Has·HasAny·HasAll(빈 집합 규칙)·Add(중복)·Remove(정확히 같은 것만), 정규형.
TEST(ScriptTag_TagSetSemantics) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(BuildDictionary(allocator, scene.dictionary));
    REQUIRE(scene.runtime.SetTagDictionary(&scene.dictionary));
    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    REQUIRE(Returned(scene.Call("Sets")));
    CHECK(scene.Execution().ReturnedSlots()[0] == static_cast<uint64>(ExpectedSets));

    // 명시 태그 번호의 오름차순 버퍼(이름 순 번호 — Character.Player가 Item.Key 앞)다.
    REQUIRE(Returned(scene.Call("Pair")));
    const sparks::VmBuffer* pair = scene.Execution().ReturnedBuffers()[0];
    REQUIRE(pair != nullptr);
    CHECK(pair->kind == sparks::VmBufferKind::TagSet);
    const Span<const uint64> tags = sparks::VmTagSetTags(pair);
    REQUIRE(tags.Size() == 2);
    CHECK(tags[0] == Number(scene.dictionary, "Character.Player"));
    CHECK(tags[1] == Number(scene.dictionary, "Item.Key"));

    // 빈 집합은 null이다(값 같음이 slot 비교라 하나의 빈 값).
    REQUIRE(Returned(scene.Call("Emptied")));
    CHECK(scene.Execution().ReturnedBuffers()[0] == nullptr);
    scene.Execution().ReleaseReturned();
}

// 링크 거부 사유: 모르는 태그, 사전 없음, 공급자 없는 리터럴, 등록 안 된 host 언어 함수.
TEST(ScriptTag_LinkRefusals) {
    SystemAllocator allocator;
    struct Case {
        StringView program;
        bool dictionary;
        StringView fragment;
    };
    const Case cases[] = {
        {"fn Bad(): Tag {\n    return Tag(\"No.Such\");\n}\n", true,
         "unknown tag 'No.Such' (not in the tag dictionary)"},
        {"fn Bad(): Tag {\n    return Tag(\"Item.Key\");\n}\n", false,
         "no tag dictionary is bound to the script runtime"},
        {"fn Bad(): bool {\n    return Tag.Find(\"Item.Key\") != null;\n}\n", false,
         "no tag dictionary is bound to the script runtime"},
        {"fn Bad(): bool {\n    _ = Action(\"Jump\");\n    return true;\n}\n", true,
         "no literal provider for 'InputAction' (registered by the ScriptInput bridge)"},
        {"fn Bad(): bool {\n    return CVars.Find<int>(\"r.Test\") == null;\n}\n", true,
         "the host language function is not available yet (registered by the script session of "
         "ScriptWorld)"},
    };
    for (const Case& entry : cases) {
        Scene scene(allocator);
        REQUIRE(BuildDictionary(allocator, scene.dictionary));
        if (entry.dictionary) {
            REQUIRE(scene.runtime.SetTagDictionary(&scene.dictionary));
        }

        StringBuilder<256> reason(allocator);
        CHECK(!scene.Add(entry.program, reason));
        CHECK(scene.module != nullptr);
        const bool found = reason.View().Find(entry.fragment, StringComparison::CaseSensitive) !=
                           StringView::NotFound;
        if (!found) {
            FailWith("reason", reason.View());
        }

        CHECK(found);
    }
}

// 등록 규칙(내장 이름 AlreadyExists, 모듈 뒤 WrongContext, 모듈 뒤 다른 사전 거부)과 시험 공급자의
// bind·make·call.
TEST(ScriptTag_ProviderRegistrationAndCapture) {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene(allocator);
    REQUIRE(BuildDictionary(allocator, scene.dictionary));
    REQUIRE(scene.runtime.SetTagDictionary(&scene.dictionary));
    TestProviders providers;
    ScriptLiteralProvider tag{"Tag", &providers, &TestProviders::BindAction,
                              &TestProviders::MakeAction};
    CHECK(scene.runtime.RegisterLiteralProvider(tag).Error() == ErrorCode::AlreadyExists);
    ScriptLanguageFunction has{"TagSet.Has", &providers, &TestProviders::BindFind,
                               &TestProviders::CallFind};
    CHECK(scene.runtime.RegisterLanguageFunction(has).Error() == ErrorCode::AlreadyExists);
    ScriptLiteralProvider empty{"", &providers, &TestProviders::BindAction,
                                &TestProviders::MakeAction};
    CHECK(scene.runtime.RegisterLiteralProvider(empty).Error() == ErrorCode::InvalidArgument);

    ScriptLiteralProvider action{"InputAction", &providers, &TestProviders::BindAction,
                                 &TestProviders::MakeAction};
    REQUIRE(scene.runtime.RegisterLiteralProvider(action));
    CHECK(scene.runtime.RegisterLiteralProvider(action).Error() == ErrorCode::AlreadyExists);
    ScriptLanguageFunction find{"CVars.Find", &providers, &TestProviders::BindFind,
                                &TestProviders::CallFind};
    REQUIRE(scene.runtime.RegisterLanguageFunction(find));

    StringBuilder<256> reason(allocator);
    const bool added = scene.Add(ProviderProgram, reason);
    if (!added) {
        FailWith("link", reason.View());
    }

    REQUIRE(added);
    CHECK(providers.literalBinds == 1);
    CHECK(providers.functionBinds == 1);
    CHECK(StringView(providers.text) == "Jump");
    REQUIRE(Returned(scene.Call("Jump")));
    CHECK(providers.literalMakes == 1);
    REQUIRE(Returned(scene.Call("Probe")));
    CHECK(scene.Execution().ReturnedSlots()[0] == 1);
    CHECK(providers.functionCalls == 1);

    // 모듈 뒤에는 등록·다른 사전을 받지 않는다(같은 사전은 받는다).
    ScriptLiteralProvider late{"Text", &providers, &TestProviders::BindAction,
                               &TestProviders::MakeAction};
    CHECK(scene.runtime.RegisterLiteralProvider(late).Error() == ErrorCode::WrongContext);
    ScriptLanguageFunction lateFunction{"Text.Find", &providers, &TestProviders::BindFind,
                                        &TestProviders::CallFind};
    CHECK(scene.runtime.RegisterLanguageFunction(lateFunction).Error() == ErrorCode::WrongContext);
    tags::TagDictionary other(allocator);
    CHECK(scene.runtime.SetTagDictionary(&other).Error() == ErrorCode::WrongContext);
    CHECK(scene.runtime.SetTagDictionary(nullptr).Error() == ErrorCode::WrongContext);
    CHECK(scene.runtime.SetTagDictionary(&scene.dictionary));
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("must be registered before any module is added"));
    CHECK(CapturedScriptLogs.Contains("cannot switch to another tag dictionary"));
    CHECK(CapturedScriptLogs.Contains("a provider for this kind already exists"));
}

// 초기값 캡처 중의 host 언어 함수는 CALLN과 같이 부르지 않는다(NeedsInit — 22절 a-D3).
TEST(ScriptTag_CaptureRefusesHostFunctions) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(BuildDictionary(allocator, scene.dictionary));
    REQUIRE(scene.runtime.SetTagDictionary(&scene.dictionary));
    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    const uint32 holder = ClassNamed(*scene.module, "Holder");
    REQUIRE(holder != sparks::NoBytecodeIndex);
    auto& classes = const_cast<sparks::BytecodeModule*>(scene.module)->classes;
    classes[holder].initializer = FunctionNamed(*scene.module, "FindInit");
    sparks::VmInitialValues values(allocator);
    auto captured = scene.runtime.Session().CaptureInitialValues(*scene.linked, holder, values);
    REQUIRE(captured);
    CHECK(captured.Value() == sparks::VmCaptureOutcome::NeedsInit);
    CHECK(values.module == nullptr);
}

} // namespace script_tag_tests_file
