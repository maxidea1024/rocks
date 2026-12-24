#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Test.h>

// 디버거 표 시험이다(Docs/Design/SparksDebugger.ko.md 3절, DB1): 문장 시작의 자리, 지역 변수가
// 레지스터에 있는 구간, keepLocals, 넘칠 때 늘리지 않는 할당, 왕복과 변조 거부.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_debug_table_tests_file {

namespace {

// 시험 class의 기반이다.
constexpr StringView Schema = R"({
  "format": 1,
  "package": "Rocks",
  "module": "Engine",
  "types": [
    {
      "name": "Thing",
      "id": "5a7e00000000000000000000000d0001",
      "kind": "object",
      "scriptExtensible": true
    }
  ]
}
)";

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources) {
    }

    // program 하나를 컴파일한다. 진단이 있거나 실패하면 null이다.
    const BytecodeModule* Compile(StringView program, bool keepLocals) noexcept {
        auto manifest = sources.TryAdd(
            "Game/SparksPackage.json5", R"({ name: "Game", sparks: 1, profile: "full" })",
            diagnostics);
        if (!manifest) {
            return nullptr;
        }

        auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", Schema, diagnostics);
        if (!schema || !compilation.AddBindingSchema(schema.Value())) {
            return nullptr;
        }

        auto package = compilation.AddPackage(manifest.Value());
        auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
        if (!package || !source) {
            return nullptr;
        }

        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!module || !compilation.SetKeepLocals(keepLocals) || !compilation.Check(diagnostics) ||
            diagnostics.Count() != 0) {
            SystemAllocator memory;
            StringBuilder<1024> text(memory);
            static_cast<void>(AppendDiagnostics(text, sources, diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return nullptr;
        }

        return compilation.ModuleBytecode(module.Value());
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
};

// line에서 시작하는 문장의 수다.
uint32 StatementsAt(const BytecodeModule& module, uint32 line) noexcept {
    uint32 count = 0;
    for (const BytecodeStatement& statement : module.statements) {
        count += statement.line == line ? 1 : 0;
    }

    return count;
}

// line에서 시작하는 첫 문장의 단어 번호다(없으면 NoBytecodeIndex).
uint32 WordAt(const BytecodeModule& module, uint32 line) noexcept {
    for (const BytecodeStatement& statement : module.statements) {
        if (statement.line == line) {
            return statement.word;
        }
    }

    return NoBytecodeIndex;
}

// 모듈 단어 word에서 값이 레지스터에 있는 지역 name의 항목이다(없으면 null).
const BytecodeLocal* LocalAt(const BytecodeModule& module, StringView name, uint32 word) noexcept {
    for (const BytecodeLocal& local : module.locals) {
        const uint32 first = module.functions[local.function].firstWord;
        if (module.String(local.name) == name && word >= first + local.firstAddress &&
            word < first + local.endAddress) {
            return &local;
        }
    }

    return nullptr;
}

constexpr StringView Program = R"(fn Add(a: int, b: int): int {
    return a + b;
}

fn Run(count: int): int {
    var total = 0;
    let early = count * 3;
    total = Add(
        total,
        early
    );
    for (i in 0..<count) {
        let doubled = i * 2;
        if (doubled > 4) {
            total += doubled;
        } else {
            let half = Math.Div(total, 2);
            total = half;
        }
    }

    for (left in 0..<2) {
        total -= left;
    }

    let name = "done";
    Log.Info("${name} ${total}");
    return total;
}
)";

} // namespace

TEST(SparksDebugTables_StatementsStartAtTheirOwnLine) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(Program, true);
    REQUIRE(module != nullptr);
    // 문장마다 하나다. 여러 줄 호출식은 첫 줄에만 있고, 인자의 줄에는 없다.
    const uint32 single[] = {2, 6, 7, 8, 12, 13, 14, 15, 17, 18, 22, 23, 26, 27, 28};
    for (const uint32 line : single) {
        CHECK(StatementsAt(*module, line) == 1);
    }

    const uint32 none[] = {1, 3, 4, 5, 9, 10, 11, 16, 19, 20, 21, 24, 25, 29};
    for (const uint32 line : none) {
        CHECK(StatementsAt(*module, line) == 0);
    }

    // 문장의 명령 앞 순서는 단어 번호 순이다.
    for (usize at = 1; at < module->statements.Size(); ++at) {
        CHECK(module->statements[at - 1].word < module->statements[at].word);
    }
}

// 본문의 지역은 닫는 `}`에서도 보인다(끝날 때의 값을 본다). 안쪽 블록의 지역은 아니다.
TEST(SparksDebugTables_BodyLocalsAreVisibleAtTheClosingBrace) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(R"(fn Show(count: int) {
    let doubled = count * 2;
    if (doubled > 4) {
        let inner = doubled + 1;
        Log.Info("${inner}");
    }

    let name = "done";
    Log.Info(name);
}

fn Early(count: int) {
    if (count > 4) {
        return;
    }

    let last = count;
    Log.Info("${last}");
}
)",
                                                   true);
    REQUIRE(module != nullptr);
    CHECK(StatementsAt(*module, 10) == 1);
    CHECK(LocalAt(*module, "count", WordAt(*module, 10)) != nullptr);
    CHECK(LocalAt(*module, "doubled", WordAt(*module, 10)) != nullptr);
    CHECK(LocalAt(*module, "name", WordAt(*module, 10)) != nullptr);
    CHECK(LocalAt(*module, "inner", WordAt(*module, 10)) == nullptr);
    CHECK(StatementsAt(*module, 14) == 1);
    CHECK(StatementsAt(*module, 19) == 1);
    CHECK(LocalAt(*module, "last", WordAt(*module, 19)) != nullptr);
}

// `while`의 조건은 반복마다 실행하는 단어에 있다: 되돌아가는 JMP의 대상이 그 문장이다. 바로 다음
// 반복에 들어가는 자리에서도, 다른 반복 안에서도 같다.
TEST(SparksDebugTables_WhileStopsAtEveryCondition) {
    SystemAllocator allocator;
    constexpr bool Options[] = {false, true};
    for (const bool keep : Options) {
        Fixture fixture(allocator);
        const BytecodeModule* module = fixture.Compile(R"(@test async fn Count() {
    var outer = 0;
    while (outer < 12) {
        var inner = 0;
        while (inner < outer) {
            inner += 1;
            await NextTick();
        }

        outer += 1;
        await NextTick();
    }

    while (outer > 2) {
        while (outer > 9) {
            outer -= 2;
            await NextTick();
        }

        outer -= 1;
        await NextTick();
    }
}
)",
                                                       keep);
        REQUIRE(module != nullptr);
        const uint32 loops[] = {3, 5, 14, 15};
        for (const uint32 line : loops) {
            CHECK(StatementsAt(*module, line) == 1);
            const uint32 word = WordAt(*module, line);
            bool reached = false;
            for (uint32 at = word + 1; at < module->words.Size(); ++at) {
                const uint32 code = module->words[at];
                reached = reached || (DecodeOpcode(code) == Opcode::Jmp &&
                                      int64(at) + 1 + DecodeSBx(code) == int64(word));
            }

            CHECK(reached);
        }
    }
}

// `break;`·`continue;`는 자기 자리를 가진다. 이어지는 문장이 그 문장의 시작을 물려받지 않는다.
TEST(SparksDebugTables_JumpsKeepTheirOwnStatement) {
    SystemAllocator allocator;
    constexpr StringView Jumps = R"(fn Find(limit: int): int {
    var at = 0;
    for (step in 0..<limit) {
        at += step;
        if (at == 3) {
            continue;
        }

        if (at == 5) {
            break;
        }
    }

    return at;
}
)";
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(Jumps, true);
    REQUIRE(module != nullptr);
    const uint32 lines[] = {2, 3, 4, 5, 6, 9, 10, 14};
    for (const uint32 line : lines) {
        CHECK(StatementsAt(*module, line) == 1);
    }

    CHECK(module->statements.Size() == 8);
    CHECK(DecodeOpcode(module->words[WordAt(*module, 6)]) == Opcode::Jmp);
    CHECK(DecodeOpcode(module->words[WordAt(*module, 10)]) == Opcode::Jmp);
    // 끄면 필요 없는 JMP를 내지 않고, 그 문장의 자리도 없다(다른 문장의 줄로 옮기지 않는다).
    Fixture plain(allocator);
    const BytecodeModule* released = plain.Compile(Jumps, false);
    REQUIRE(released != nullptr);
    CHECK(released->words.Size() <= module->words.Size());
    CHECK(StatementsAt(*released, 14) == 1);
}

// 함수마다 선언의 줄 범위가 있다.
TEST(SparksDebugTables_FunctionsKnowTheirLines) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(Program, true);
    REQUIRE(module != nullptr);
    REQUIRE(module->functions.Size() == 2);
    CHECK(module->functions[0].firstLine == 1 && module->functions[0].lastLine == 3);
    CHECK(module->functions[1].firstLine == 5 && module->functions[1].lastLine == 29);
}

// 필드 초기값은 문장처럼 멈출 수 있고, 초기값이 없는 필드는 아니다. `$init`은 class의 범위다.
TEST(SparksDebugTables_FieldInitializersAreStatements) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(R"(fn Twice(value: int): int { return value * 2; }

class Probe : Thing {
    var Plain: int;
    var Seven = 7;
    var Made = 21 *
        2;
    fn Get(): int { return Made; }

    /// Counts the visits.
    @save
    var Visits = 3;
}
)",
                                                   true);
    REQUIRE(module != nullptr);
    CHECK(StatementsAt(*module, 4) == 0);
    CHECK(StatementsAt(*module, 5) == 1);
    CHECK(StatementsAt(*module, 6) == 1);
    CHECK(StatementsAt(*module, 7) == 0);
    // 문서 주석과 attribute의 줄이 아니라 선언의 줄이다.
    CHECK(StatementsAt(*module, 10) == 0);
    CHECK(StatementsAt(*module, 11) == 0);
    CHECK(StatementsAt(*module, 12) == 1);
    // 초기화 함수에서도 this가 보인다.
    const uint32 seven = WordAt(*module, 5);
    uint32 selves = 0;
    for (const BytecodeLocal& local : module->locals) {
        const BytecodeFunction& function = module->functions[local.function];
        selves += module->String(local.name) == StringView("this") &&
                          (local.flags & BytecodeLocalParameter) != 0 &&
                          seven >= function.firstWord + local.firstAddress &&
                          seven < function.firstWord + local.endAddress
                      ? 1
                      : 0;
    }

    CHECK(selves == 1);
    uint32 whole = 0;
    for (const BytecodeFunction& function : module->functions) {
        whole += function.firstLine == 3 && function.lastLine == 13 ? 1 : 0;
    }

    CHECK(whole == 1);
}

TEST(SparksDebugTables_LocalsFollowTheirScope) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(Program, true);
    REQUIRE(module != nullptr);
    // keepLocals: 마지막으로 쓴 뒤에도 블록이 끝날 때까지 있다.
    const BytecodeLocal* early = LocalAt(*module, "early", WordAt(*module, 28));
    REQUIRE(early != nullptr);
    CHECK(early->bank == BytecodeBank::Scalar && early->slots == 1 && early->flags == 0);
    CHECK(module->String(early->type) == StringView("int"));
    const BytecodeLocal* count = LocalAt(*module, "count", WordAt(*module, 28));
    REQUIRE(count != nullptr);
    CHECK(count->flags == BytecodeLocalParameter);
    // 선언 문장에서는 아직 없다.
    CHECK(LocalAt(*module, "early", WordAt(*module, 7)) == nullptr);
    // 안쪽 블록의 이름은 그 블록에서만 보인다(else의 half는 then에서, 반복의 이름은 밖에서 없다).
    CHECK(LocalAt(*module, "doubled", WordAt(*module, 15)) != nullptr);
    CHECK(LocalAt(*module, "doubled", WordAt(*module, 18)) != nullptr);
    CHECK(LocalAt(*module, "half", WordAt(*module, 18)) != nullptr);
    CHECK(LocalAt(*module, "half", WordAt(*module, 15)) == nullptr);
    CHECK(LocalAt(*module, "i", WordAt(*module, 13)) != nullptr);
    CHECK(LocalAt(*module, "i", WordAt(*module, 28)) == nullptr);
    CHECK(LocalAt(*module, "doubled", WordAt(*module, 28)) == nullptr);
    // 마지막으로 읽은 변수도 남는다.
    const BytecodeLocal* name = LocalAt(*module, "name", WordAt(*module, 28));
    REQUIRE(name != nullptr);
    CHECK(name->bank == BytecodeBank::Buf);
    CHECK(module->String(name->type) == StringView("string"));

    // 끄면 마지막으로 읽은 뒤에는 없다고 답한다(다른 값이 쓰는 레지스터를 가리키지 않는다).
    Fixture plain(allocator);
    const BytecodeModule* released = plain.Compile(Program, false);
    REQUIRE(released != nullptr);
    CHECK(LocalAt(*released, "early", WordAt(*released, 28)) == nullptr);
    CHECK(LocalAt(*released, "name", WordAt(*released, 28)) == nullptr);
    CHECK(LocalAt(*released, "total", WordAt(*released, 28)) != nullptr);
    CHECK(LocalAt(*released, "count", WordAt(*released, 28)) != nullptr);
}

// 같은 자리에서 보이는 두 변수가 레지스터를 나눠 쓰지 않는다.
TEST(SparksDebugTables_VisibleLocalsNeverShareRegisters) {
    SystemAllocator allocator;
    constexpr bool Options[] = {false, true};
    for (const bool keep : Options) {
        Fixture fixture(allocator);
        const BytecodeModule* module = fixture.Compile(Program, keep);
        REQUIRE(module != nullptr);
        REQUIRE(module->locals.Size() > 4);
        for (usize left = 0; left < module->locals.Size(); ++left) {
            for (usize right = left + 1; right < module->locals.Size(); ++right) {
                const BytecodeLocal& a = module->locals[left];
                const BytecodeLocal& b = module->locals[right];
                const bool together = a.function == b.function && a.bank == b.bank &&
                                      a.firstAddress < b.endAddress &&
                                      b.firstAddress < a.endAddress;
                CHECK(!together || a.first + a.slots <= b.first || b.first + b.slots <= a.first);
            }
        }
    }
}

// 범위 끝까지 살리면 레지스터가 모자라는 함수는 살리지 않고 컴파일한다(S1150이 옵션에 따라 달라지지
// 않는다). 되돌린 자리에 앞 시도의 항목이 남지 않는다.
TEST(SparksDebugTables_KeepLocalsFallsBackWhenItDoesNotFit) {
    SystemAllocator allocator;
    StringBuilder<32768> narrow(allocator);
    narrow.Append("fn Narrow(x: int): int {\n    var total = 0;\n");
    for (uint32 index = 0; index < 300; ++index) {
        narrow.AppendFormat("    let b{} = x + {};\n    total += b{};\n", index, index, index);
    }

    narrow.Append("    return total;\n}\n\nfn After(): int {\n    let kept = 1;\n    Log.Info(\"${kept}\");\n"
                  "    return 2;\n}\n");
    REQUIRE(!narrow.HasFailed());
    Fixture kept(allocator);
    Fixture plain(allocator);
    const BytecodeModule* with = kept.Compile(narrow.View(), true);
    const BytecodeModule* without = plain.Compile(narrow.View(), false);
    REQUIRE(with != nullptr && without != nullptr);
    REQUIRE(with->functions.Size() == 2 && without->functions.Size() == 2);
    CHECK(with->functions[0].registers[0] == without->functions[0].registers[0]);
    REQUIRE(with->functions[0].wordCount == without->functions[0].wordCount);
    for (uint32 at = 0; at < with->functions[0].wordCount; ++at) {
        CHECK(with->words[at] == without->words[at]);
    }

    CHECK(with->locations.Size() == with->words.Size());
    CHECK(VerifyBytecode(*with).error == BytecodeLoadError::None);
    // 뒤 함수는 다시 살린다.
    CHECK(LocalAt(*with, "kept", WordAt(*with, 609)) != nullptr);
    CHECK(LocalAt(*without, "kept", WordAt(*without, 609)) == nullptr);
}

// `await`를 건너는 지역이다: 기다리는 문장마다 시작이 하나이고, 정지 중 보존할 레지스터에 보이는
// 지역이 모두 든다(멈춘 뒤 다시 실행해도 값이 남는다).
TEST(SparksDebugTables_LocalsLiveAcrossAwait) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(R"(class Probe : Thing {
    async fn Wait(count: int): int {
        let early = count * 3;
        await NextTick();
        let late = early + 1;
        await NextTick();
        return late;
    }
}
)",
                                                   true);
    REQUIRE(module != nullptr);
    const uint32 lines[] = {3, 4, 5, 6, 7};
    for (const uint32 line : lines) {
        CHECK(StatementsAt(*module, line) == 1);
    }

    CHECK(LocalAt(*module, "early", WordAt(*module, 7)) != nullptr);
    CHECK(LocalAt(*module, "late", WordAt(*module, 7)) != nullptr);
    uint32 checked = 0;
    for (usize index = 0; index < module->functions.Size(); ++index) {
        const BytecodeFunction& function = module->functions[index];
        for (uint32 at = function.firstAwait; at < function.firstAwait + function.awaitCount;
             ++at) {
            const BytecodeAwaitPoint& point = module->awaits[at];
            for (const BytecodeLocal& local : module->locals) {
                // 매개변수는 할당이 함수 끝까지 자리를 지킨다(다 읽은 뒤에는 표에 없다).
                if (local.function != index || (local.flags & BytecodeLocalParameter) != 0 ||
                    point.address < local.firstAddress ||
                    point.address + 1 >= local.endAddress) {
                    continue;
                }

                bool saved = false;
                for (uint32 range = point.firstLive; range < point.firstLive + point.liveCount;
                     ++range) {
                    const BytecodeLiveRange& live = module->liveRanges[range];
                    saved = saved || (live.bank == local.bank && live.first <= local.first &&
                                      local.first + local.slots <= live.first + live.count);
                }

                CHECK(saved);
                ++checked;
            }
        }
    }

    CHECK(checked == 3); // 첫 await의 early, 둘째 await의 early·late
}

TEST(SparksDebugTables_RoundTripAndTampering) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    const BytecodeModule* module = fixture.Compile(Program, true);
    REQUIRE(module != nullptr);
    Array<uint8> file(allocator);
    REQUIRE(WriteBytecodeFile(*module, file));
    auto verify = [&](auto&& change) noexcept {
        BytecodeModule loaded(allocator);
        BytecodeRejection rejection;
        if (!ReadBytecodeFile(file.View(), loaded, rejection) ||
            loaded.statements.Size() != module->statements.Size() ||
            loaded.locals.Size() != module->locals.Size()) {
            return BytecodeLoadError::Truncated;
        }

        change(loaded);
        return VerifyBytecode(loaded).error;
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.statements[1].word = m.statements[0].word;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.statements[m.statements.Size() - 1].word = static_cast<uint32>(m.words.Size());
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.statements[0].line = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.statements[0].column = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.locals[0].function = static_cast<uint32>(m.functions.Size());
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[0].name = NoBytecodeIndex; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[0].type = NoBytecodeIndex; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[0].slots = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[0].first = 255; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[0].flags = 0x80; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.locals[0].endAddress = m.locals[0].firstAddress;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.locals[0].endAddress = m.functions[m.locals[0].function].wordCount + 1;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.locals[1] = m.locals[0]; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeLocal first = m.locals[0];
              m.locals[0] = m.locals[1];
              m.locals[1] = first;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeStatement first = m.statements[0];
              m.statements[0] = m.statements[1];
              m.statements[1] = first;
          }) == Bad);
    // 함수 밖의 단어를 가리키는 문장이다. 그 단어는 명령이 아닐 수 있으므로 읽지 않고 거부한다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              const uint32 stray = static_cast<uint32>(m.words.Size());
              static_cast<void>(m.words.TryPushBack(0xFFFFFFFFu));
              static_cast<void>(m.locations.TryPushBack(BytecodeLocation{1, 1}));
              static_cast<void>(m.statements.TryPushBack(BytecodeStatement{stray, 1, 1}));
          }) == Bad);
    // EXTRA 단어는 문장의 시작이 아니다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              for (usize at = m.statements.Size(); at > 0; --at) {
                  const uint32 end = at < m.statements.Size()
                                         ? m.statements[at].word
                                         : static_cast<uint32>(m.words.Size());
                  for (uint32 word = m.statements[at - 1].word; word < end; ++word) {
                      if (DecodeOpcode(m.words[word]) == Opcode::Extra) {
                          m.statements[at - 1].word = word;
                          return;
                      }
                  }
              }
          }) == Bad);
    // 파일에 적힌 마지막 지역 변수의 bank(끝에서 둘째 byte)가 없는 bank면 읽지 않는다.
    Array<uint8> broken(allocator);
    REQUIRE(broken.TryAppend(file.View()));
    CHECK(broken[broken.Size() - 2] ==
          static_cast<uint8>(module->locals[module->locals.Size() - 1].bank));
    broken[broken.Size() - 2] = static_cast<uint8>(BytecodeBankCount);
    BytecodeModule rejected(allocator);
    BytecodeRejection rejection;
    CHECK(!ReadBytecodeFile(broken.View(), rejected, rejection));
    CHECK(rejection.error == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].lastLine = 0; }) ==
          BytecodeLoadError::BadFunction);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].firstLine = 0; }) ==
          BytecodeLoadError::BadFunction);
}

} // namespace sparks_debug_table_tests_file
