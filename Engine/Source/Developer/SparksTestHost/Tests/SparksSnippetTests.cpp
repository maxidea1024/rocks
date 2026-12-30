#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <SparksCompiler/Snippet.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 실행 중에 보낸 문장의 시험이다(Docs/Design/SparksRelease.ko.md 8.1·8.2절, EI9d1): 선언 묶음의
// 내용과 변조, 이름의 자동 import, 마지막 식의 값, 막는 글, 진단의 줄·열. 원래 소스로 만든
// 프로그램에 이어 돌린다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_snippet_tests_file {

namespace {

struct Input {
    DeclarationKind kind;
    uint32 package;
    StringView path;
    StringView text;
};

constexpr Input Inputs[] = {
    {DeclarationKind::Schema, 0, "Error.sparkbind.json",
     R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })"},
    {DeclarationKind::Manifest, 0, "Game/SparksPackage.json5",
     R"({ name: "Game", sparks: 1, profile: "full", dependencies: ["Lib"] })"},
    {DeclarationKind::Manifest, 1, "Lib/SparksPackage.json5",
     R"({ name: "Lib", sparks: 1, profile: "full" })"},
    {DeclarationKind::Module, 0, "Combat/Score.spark", R"(// 점수
import Lib.Shapes;

/// 가장 큰 점수다.
const Limit: int = 100; // 끝 주석

/// 결과 하나다.
struct Hit {
    var Amount = 2.5; /* 피해 */
    var Kind = Element.Ice;
    var Ranks: Array<Array<int>> = [[1, 2]];

    fn Twice(): float {
        return Amount * 2.0;
    }
}

interface Named {
    fn Label(): string;
}

fn TotalOf(hits: Array<Hit>): float {
    var total = 0.0;
    for (hit in hits) {
        total += hit.Amount; // } 는 끝이 아니다
    }

    return total;
}

fn Note(text: string) {
    Log.Info("} ${text} {");
}
)"},
    {DeclarationKind::Module, 0, "Names.spark", R"(import Combat.Score;

fn Greeting(name: string): string {
    return "hi ${name}";
}

fn Twin(): int {
    return 1;
}

fn Cap(): int {
    return Limit;
}

fn OnlyHere(value: int): int {
    return value + 1;
}

fn Find(ok: bool): Result<int> {
    if (ok) {
        return 4;
    }

    return Error.NotFound;
}

fn Wrap(value: int): Result<int> {
    return value + 1;
}
)"},
    {DeclarationKind::Module, 1, "Shapes.spark", R"(enum Element {
    Fire,
    Ice
}

fn Twin(): int {
    return 2;
}
)"},
};

bool Fill(ScriptDeclarations& declarations) noexcept {
    for (const Input& input : Inputs) {
        if (!declarations.Add(input.kind, input.package, input.path, input.text)) {
            return false;
        }
    }

    return true;
}

class Quiet final : public VmValueHost {};

// 원래 소스로 만든 프로그램과 그 선언만 가진 snippet 컴파일러다.
class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : allocator_(allocator), sources_(allocator), diagnostics_(allocator),
          compilation_(allocator, sources_),
          links_{VmLinkedModule(allocator), VmLinkedModule(allocator), VmLinkedModule(allocator)},
          session_(allocator, nullptr), compiler_(allocator) {
    }

    bool Build() noexcept {
        for (const Input& input : Inputs) {
            auto id = sources_.TryAdd(input.path, input.text, diagnostics_);
            CHECK(id);
            if (input.kind == DeclarationKind::Schema) {
                CHECK(compilation_.AddBindingSchema(id.Value()));
            } else if (input.kind == DeclarationKind::Manifest) {
                CHECK(compilation_.AddPackage(id.Value()));
            } else {
                CHECK(compilation_.AddModule(input.package, id.Value(), input.path));
            }
        }

        CHECK(compilation_.Check(diagnostics_));
        StringBuilder<256> reason(allocator_);
        if (!diagnostics_.IsEmpty()) {
            static_cast<void>(AppendDiagnostics(reason, sources_, diagnostics_));
            platform::WriteDiagnostic(reason.View().Data(), reason.View().ByteCount());
            return false;
        }

        const BytecodeModule* modules[Modules] = {};
        VmLinkedModule* links[Modules] = {};
        for (uint32 at = 0; at < Modules; ++at) {
            modules[at] = compilation_.ModuleBytecode(at);
            links[at] = &links_[at];
            if (modules[at] == nullptr || !LinkModule(*modules[at], nullptr, links_[at], reason)) {
                return false;
            }
        }

        if (!LinkImports(links, reason)) {
            return false;
        }

        for (const VmLinkedModule& link : links_) {
            if (!session_.AddModule(link)) {
                return false;
            }
        }

        // 묶음을 파일로 쓰고 읽어 게임과 같은 길로 연다.
        const ContentHash program = HashScriptProgram(modules);
        ScriptDeclarations written(allocator_);
        ScriptDeclarations read(allocator_);
        Array<uint8> bytes(allocator_);
        return Fill(written) && written.Write(program, bytes) &&
               read.Read(bytes.View(), program, reason) && compiler_.Open(Move(read), reason);
    }

    // source를 돌려 값의 표기를 돌려준다. 값이 없으면 빈 글자다.
    void Expect(StringView source, StringView expected, StringView module = "") noexcept {
        BytecodeModule code(allocator_);
        StringBuilder<256> problems(allocator_);
        auto compiled = compiler_.Compile(source, module, code, problems);
        CHECK(compiled && compiled.Value() && problems.View().IsEmpty());
        if (!compiled || !compiled.Value()) {
            Explain(source, problems.View());
            return;
        }

        VmLinkedModule link(allocator_);
        VmLinkedModule* const links[] = {&link};
        const VmLinkedModule* const targets[] = {&links_[0], &links_[1], &links_[2]};
        StringBuilder<256> reason(allocator_);
        CHECK(code.functions.Size() == 1);
        if (!LinkModule(code, nullptr, link, reason) || !LinkImports(links, targets, reason)) {
            CHECK(false);
            Explain(source, reason.View());
            return;
        }

        auto called = session_.CallFunction(link, 0, {}, {}, {});
        CHECK(called && called.Value().outcome == VmOutcome::Returned);
        VmDebugLocal local;
        for (const BytecodeLocal& entry : code.locals) {
            if (code.String(entry.name) == "$result") {
                local.type = code.String(entry.type);
                local.bank = entry.bank;
                local.available = true;
            }
        }

        StringBuilder<128> value(allocator_);
        if (local.available) {
            local.values = session_.Execution().ReturnedSlots();
            local.buffers = session_.Execution().ReturnedBuffers();
            VmValueView view;
            Quiet host;
            CHECK(VmViewLocal(code, local, view));
            CHECK(VmAppendValue(view, host, value));
        } else {
            CHECK(session_.Execution().ReturnedSlots().IsEmpty() &&
                  session_.Execution().ReturnedBuffers().IsEmpty());
        }

        CHECK(value.View() == expected);
        if (value.View() != expected) {
            Explain(source, value.View());
        }

        session_.Execution().ReleaseReturned();
        CHECK(!session_.References(link));
        session_.ForgetCode(link);
    }

    // source가 값 없이 outcome으로 끝난다. 놓은 코드의 기록은 남지 않는다.
    void Stops(StringView source, VmOutcome outcome) noexcept {
        BytecodeModule code(allocator_);
        StringBuilder<256> problems(allocator_);
        auto compiled = compiler_.Compile(source, {}, code, problems);
        CHECK(compiled && compiled.Value());
        if (!compiled || !compiled.Value()) {
            Explain(source, problems.View());
            return;
        }

        VmLinkedModule link(allocator_);
        VmLinkedModule* const links[] = {&link};
        const VmLinkedModule* const targets[] = {&links_[0], &links_[1], &links_[2]};
        StringBuilder<256> reason(allocator_);
        CHECK(LinkModule(code, nullptr, link, reason));
        CHECK(LinkImports(links, targets, reason));
        auto called = session_.CallFunction(link, 0, {}, {}, {});
        CHECK(called && called.Value().outcome == outcome);
        CHECK(session_.Faults().IsEmpty() == (outcome != VmOutcome::Faulted));
        session_.Execution().ReleaseReturned();
        CHECK(!session_.References(link));
        session_.ForgetCode(link);
        CHECK(session_.Faults().IsEmpty());
    }

    // source를 거부한다. problems는 expected로 시작한다.
    void Refuse(StringView source, StringView expected, StringView module = "") noexcept {
        BytecodeModule code(allocator_);
        StringBuilder<256> problems(allocator_);
        auto compiled = compiler_.Compile(source, module, code, problems);
        const bool refused = compiled && !compiled.Value() &&
                             problems.View().StartsWith(expected, StringComparison::CaseSensitive);
        CHECK(refused);
        if (!refused) {
            Explain(source, problems.View());
        }
    }

private:
    static constexpr uint32 Modules = 3;

    void Explain(StringView source, StringView got) noexcept {
        StringBuilder<512> note(allocator_);
        note.AppendFormat("'{}' gave '{}'\n", source, got);
        platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
    }

    Allocator& allocator_;
    SourceSet sources_;
    DiagnosticList diagnostics_;
    Compilation compilation_;
    VmLinkedModule links_[Modules];
    VmSession session_;
    SnippetCompiler compiler_;
};

} // namespace

// 모듈에서 본문과 주석만 빠지고 선언은 그대로 남는다.
TEST(SparksSnippet_DeclarationsKeepNoBodies) {
    SystemAllocator allocator;
    {
        ScriptDeclarations declarations(allocator);
        REQUIRE(Fill(declarations));
        CHECK(declarations.PackageCount() == 2);
        REQUIRE(declarations.Files().Size() == 6);
        CHECK(declarations.Files()[3].text.View() ==
              "import Lib.Shapes; const Limit: int = 100; struct Hit { var Amount = 2.5; "
              "var Kind = Element.Ice; var Ranks: Array<Array<int>> = [[1, 2]]; "
              "fn Twice(): float { } } interface Named { fn Label(): string; } "
              "fn TotalOf(hits: Array<Hit>): float { } fn Note(text: string) { }");
        CHECK(declarations.Files()[5].text.View() ==
              "enum Element { Fire, Ice } fn Twin(): int { }");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 더하는 순서와 번호를 지키고, 구문 오류가 있는 모듈은 받지 않는다.
TEST(SparksSnippet_DeclarationsRefuseBadInput) {
    SystemAllocator allocator;
    ScriptDeclarations declarations(allocator);
    const auto refused = [&](DeclarationKind kind, uint32 package, StringView path,
                             StringView text) noexcept {
        const auto added = declarations.Add(kind, package, path, text);
        return !added && added.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refused(DeclarationKind::Module, 0, "Main.spark", ""));
    CHECK(refused(DeclarationKind::Schema, 1, "Rocks.json", ""));
    CHECK(refused(DeclarationKind::Manifest, 1, "SparksPackage.json5", ""));
    CHECK(refused(DeclarationKind::Count, 0, "Main.spark", ""));
    REQUIRE(declarations.Add(DeclarationKind::Manifest, 0, "SparksPackage.json5", "{}"));
    CHECK(refused(DeclarationKind::Schema, 0, "Rocks.json", ""));
    CHECK(refused(DeclarationKind::Module, 0, "", ""));
    CHECK(refused(DeclarationKind::Module, 1, "Main.spark", ""));
    CHECK(refused(DeclarationKind::Module, 0, "Main.spark", "fn Broken( {"));
    CHECK(refused(DeclarationKind::Module, 0, "Main.spark", "\xFF"));
    CHECK(declarations.Files().Size() == 1);
    CHECK(declarations.Add(DeclarationKind::Module, 0, "Main.spark", ""));
}

// 어느 byte를 바꾸거나 어디에서 잘라도 읽지 않고, 다른 프로그램의 묶음도 읽지 않는다.
TEST(SparksSnippet_DeclarationsRefuseDamage) {
    SystemAllocator allocator;
    {
        ScriptDeclarations declarations(allocator);
        REQUIRE(Fill(declarations));
        ContentHash program;
        program.bytes[0] = 7;
        Array<uint8> bytes(allocator);
        REQUIRE(declarations.Write(program, bytes));
        ScriptDeclarations read(allocator);
        StringBuilder<256> reason(allocator);
        REQUIRE(read.Read(bytes.View(), program, reason));
        Array<uint8> again(allocator);
        REQUIRE(read.Write(program, again));
        CHECK(again.Size() == bytes.Size());
        for (usize at = 0; at < bytes.Size(); ++at) {
            REQUIRE(again[at] == bytes[at]);
        }

        const auto refuses = [&](Span<const uint8> data, const ContentHash& expected) noexcept {
            reason.Clear();
            const auto result = read.Read(data, expected, reason);
            return result                                               ? ErrorCode::None
                   : !reason.View().IsEmpty() && read.Files().IsEmpty() ? result.Error()
                                                                        : ErrorCode::None;
        };
        for (usize size = 0; size < bytes.Size(); ++size) {
            REQUIRE(refuses(bytes.View().Slice(0, size), program) == ErrorCode::CorruptData);
        }

        for (usize at = 0; at < bytes.Size(); ++at) {
            bytes[at] ^= 0x20;
            const ErrorCode error = refuses(bytes.View(), program);
            // 형식 버전 칸은 다른 버전의 파일로 읽힌다.
            REQUIRE(error == (at >= 4 && at < 8 ? ErrorCode::Unsupported : ErrorCode::CorruptData));
            bytes[at] ^= 0x20;
        }

        CHECK(refuses(bytes.View(), ContentHash()) == ErrorCode::Unsupported);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 글에 나온 이름의 모듈을 스스로 import하고, 마지막 식의 값을 돌려준다.
TEST(SparksSnippet_RunsAgainstTheProgram) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        fixture.Expect("1 + 2", "3");
        fixture.Expect("1 + 2;", "3");
        fixture.Expect("0.5;", "0.5");
        fixture.Expect("\"${1 + 1} doors\"", "\"2 doors\"");
        fixture.Expect("Limit", "100");
        fixture.Expect("Hit().Twice()", "5.0");
        fixture.Expect("let hits = [Hit(), Hit(Amount: 4.0)];\nTotalOf(hits)", "6.5");
        fixture.Expect("Hit().Kind == Element.Ice", "true");
        fixture.Expect("Hit().Ranks[0]", "2 items");
        fixture.Expect("Element.Fire", "Fire");
        fixture.Expect("Greeting(\"Ann\")", "\"hi Ann\"");
        fixture.Expect("Cap() - 1", "99");
        fixture.Expect("OnlyHere(3) + OnlyHere(9)", "14");
        // 결과가 Result여도 `try`의 실패는 실행을 끝낸다.
        fixture.Expect("let found = try Find(true);\nWrap(found)", "Ok(5)");
        fixture.Expect("Find(false)", "Error.NotFound");
        fixture.Stops("let found = try Find(false);\nWrap(found)", VmOutcome::Ended);
        fixture.Stops("try Find(false)", VmOutcome::Ended);
        fixture.Stops("var values = [1, 2];\nvalues[7] = 3;\nvalues.Count", VmOutcome::Faulted);
        // 값이 없는 글
        fixture.Expect("", "");
        fixture.Expect("// 아무것도 안 한다", "");
        fixture.Expect("var total = 1;\ntotal += 1;\n_ = total;", "");
        fixture.Expect("Note(\"x\");", "");
        fixture.Expect("if (Limit > 3) {\n    return;\n}\nNote(\"y\");", "");
        fixture.Expect("var total = 0;\nfor (i in 0..<4) {\n    total += i;\n}\ntotal", "6");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 여러 모듈이 같은 이름을 공개하면 module이 고른다.
TEST(SparksSnippet_ChoosesAmongEqualNames) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    fixture.Refuse("1;\nTwin()",
                   "2:1: error: 'Twin' is declared by several modules: Game.Names, Lib.Shapes.");
    fixture.Refuse("Twin()", "1:1: error: 'Twin'", "Combat.Score");
    fixture.Expect("Twin()", "1", "Names");
    fixture.Expect("Twin()", "2", "Shapes");
    // 고를 모듈은 겹치지 않은 이름에 영향이 없다.
    fixture.Expect("OnlyHere(3)", "4", "Shapes");
    // 쓰지 않은 이름은 겹쳐도 된다. 두 모듈을 함께 쓸 때도 겹친 이름은 고른 모듈의 것이다.
    fixture.Expect("_ = OnlyHere(3);\nElement.Fire", "Fire");
    fixture.Expect("[OnlyHere(3), Twin()][1]", "1", "Names");
    fixture.Expect("let kind = Element.Fire;\n_ = kind;\nOnlyHere(Twin())", "2", "Names");
    fixture.Expect("let kind = OnlyHere(1);\n_ = kind;\nTwin()", "2", "Shapes");
    // 인자 이름은 세지 않고, Map의 키는 센다.
    fixture.Refuse("Greeting(Twin: 1)", "1:1");
    fixture.Refuse("[Twin: 1]", "1:2: error: 'Twin' is declared by several modules: ");
}

// 문장과 식만 받는다. 진단의 줄과 열은 보낸 글의 것이다.
TEST(SparksSnippet_RefusesOtherText) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        constexpr StringView Declares = "error: Send statements and expressions only.";
        fixture.Refuse("}\nfn Other() {", Declares);
        fixture.Refuse("}\nstruct Other {", Declares);
        fixture.Refuse("Nothing()", "1:1: error S0317: ");
        fixture.Refuse("let a = 1;\n    let b = Nothing;", "2:13: error S0317: ");
        fixture.Refuse("let a = 1;", "1:5: error S0710: ");
        fixture.Refuse("await NextTick();", "1:1: error S0601: ");
        fixture.Refuse("while (true) {\n}", "1:1: error S0603: ");
        fixture.Refuse("Launch(Note(\"x\"));", "1:1: error S");
        // 기다릴 수 없으므로 요청의 결과도 받을 수 없다.
        fixture.Refuse("Saves.Exists(\"Main\")", "1:1: error S0901: ");
        fixture.Refuse("let limit = \"a\" + 1;\nlimit", "1:13: error S0406: ");
        // `return`이 있으면 마지막 식은 결과가 아니다.
        fixture.Refuse("if (Limit > 3) {\n    return;\n}\nLimit", "4:1: error S0713: ");
        fixture.Refuse("return 3;", "1:");
        fixture.Refuse("fn Other() {}", "1:");
        fixture.Refuse("import Names;", "1:");
        // 닫지 않은 글의 진단은 글 안을 가리킨다.
        fixture.Refuse("Limit +", "1:");
        fixture.Refuse("/* open", "1:1: error S0");
        fixture.Refuse("\"open", "1:");
        fixture.Refuse("\xFF", "error: The text is not UTF-8.");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Open 앞의 컴파일과 상한을 넘는 글을 거부한다. 여러 번 써도 앞 결과가 남지 않는다.
TEST(SparksSnippet_ChecksUse) {
    SystemAllocator allocator;
    SnippetCompiler compiler(allocator);
    BytecodeModule code(allocator);
    StringBuilder<256> problems(allocator);
    auto early = compiler.Compile("1", "", code, problems);
    CHECK(!early && early.Error() == ErrorCode::WrongContext);

    ScriptDeclarations declarations(allocator);
    REQUIRE(Fill(declarations));
    REQUIRE(compiler.Open(Move(declarations), problems));
    StringBuilder<> large(allocator);
    REQUIRE(large.TryAppendRepeated(' ', MaxSnippetBytes));
    auto fits = compiler.Compile(large.View(), "", code, problems);
    CHECK(fits && fits.Value());
    large.Append(" ");
    auto over = compiler.Compile(large.View(), "", code, problems);
    CHECK(!over && over.Error() == ErrorCode::CapacityExceeded);

    // 읽을 수 없는 묶음
    ScriptDeclarations broken(allocator);
    REQUIRE(broken.Add(DeclarationKind::Manifest, 0, "SparksPackage.json5", "{ name: 3 }"));
    const auto opened = compiler.Open(Move(broken), problems);
    CHECK(!opened && opened.Error() == ErrorCode::CorruptData && !problems.View().IsEmpty());
    auto closed = compiler.Compile("1", "", code, problems);
    CHECK(!closed && closed.Error() == ErrorCode::WrongContext);
}

// 여는 일과 컴파일의 할당 시도를 하나씩 실패시킨다: OutOfMemory이거나 결과가 기준과 같다.
// 실패한 뒤에도 같은 컴파일러가 다시 컴파일한다.
TEST(SparksSnippet_AllocationFailureEverywhere) {
    SystemAllocator backing;
    {
        constexpr StringView Source = "let hits = [Hit(), Hit(Amount: 4.0)];\nTotalOf(hits)";
        constexpr StringView Wrong = "let a = 1;\n    let b = Nothing;";
        Array<uint8> bytes(backing);
        const ContentHash program;
        {
            ScriptDeclarations declarations(backing);
            REQUIRE(Fill(declarations));
            REQUIRE(declarations.Write(program, bytes));
        }

        StringBuilder<512> expected(backing);
        uint64 attempts = 0;
        uint64 failures = 0;
        for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
            test::NFailAllocator allocator(backing);
            const uint64 before = backing.Stats().liveAllocations;
            {
                ScriptDeclarations read(allocator);
                SnippetCompiler compiler(allocator);
                BytecodeModule code(allocator);
                StringBuilder<512> problems(backing);
                if (failAt != 0) {
                    allocator.FailOnAttempt(failAt);
                }

                ErrorCode error = ErrorCode::None;
                const auto opened = read.Read(bytes.View(), program, problems);
                if (!opened) {
                    error = opened.Error();
                } else if (const auto ready = compiler.Open(Move(read), problems); !ready) {
                    error = ready.Error();
                } else {
                    const auto good = compiler.Compile(Source, "", code, problems);
                    const auto bad = compiler.Compile(Wrong, "", code, problems);
                    error = !good ? good.Error() : !bad ? bad.Error() : ErrorCode::None;
                    CHECK(!good || good.Value());
                    CHECK(!bad || !bad.Value());
                    if (bad && failAt == 0) {
                        expected.Append(problems.View());
                    } else if (bad) {
                        CHECK(problems.View() == expected.View());
                    }

                    allocator.DisableFailure();
                    const auto again = compiler.Compile(Source, "", code, problems);
                    CHECK(again && again.Value() && code.functions.Size() == 1);
                }

                // 다시 컴파일한 몫도 센다(실패시키지 않은 자리는 그대로 지나간다).
                if (failAt == 0) {
                    attempts = allocator.Attempts();
                    REQUIRE(error == ErrorCode::None);
                } else if (error != ErrorCode::None) {
                    CHECK(error == ErrorCode::OutOfMemory);
                    ++failures;
                }

                allocator.DisableFailure();
            }

            REQUIRE(backing.Stats().liveAllocations == before);
        }

        CHECK(failures > 0);
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace sparks_snippet_tests_file
