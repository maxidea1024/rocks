#include "ConfigTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/CVar.h>
#include <Core/ScopeExit.h>
#include <Platform/Thread.h>

// 동적 콘솔 명령과 치트 판정 시험이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.3·24.7절):
// 처음 더하기의 즉시 게시(다른 스레드 입구·자동완성·cvar.find), 같은 정의 다시 더하기와 처리기
// 쌓기(마지막이 실행 대상), 빼기(목록 어디서든 — 이름은 남는다), 처리기 없는 입력 거부(넣을 때·실행
// 때), 정의 규칙·이름 충돌, 치트 명령(치트 꺼짐·출시 규칙 Unsupported), CheatsAllowed(scope)의
// Global AND 범위 사슬 판정, 할당 실패 뒤 상태 그대로, 처리기 안의 재진입(자기 빼기·새 명령
// 더하기).
using namespace rocks;

namespace dynamic_command_test {

using namespace rocks::config;
using namespace rocks::test::config;

// 동적 명령 처리기 대상이다(받은 인자와 명령 이름을 남긴다).
struct Handler {
    explicit Handler(Allocator& allocator) noexcept : arguments(allocator), command(allocator) {
    }

    int32 calls = 0;
    String arguments;
    String command;
};

Result<void> Record(cvar::CommandContext& context, StringView arguments) noexcept {
    Handler* handler = context.Target<Handler>();
    if (handler == nullptr) {
        return context.Write("no target\n");
    }

    ++handler->calls;
    if (auto assigned = handler->arguments.TryAssign(arguments); !assigned) {
        return assigned;
    }

    if (auto assigned = handler->command.TryAssign(context.Command()); !assigned) {
        return assigned;
    }

    return context.Write("ran\n");
}

// Record와 다른 실행 함수다(정의가 다른 다시 더하기).
Result<void> RecordOther(cvar::CommandContext& context, StringView arguments) noexcept {
    return Record(context, arguments);
}

Result<void> Fail(cvar::CommandContext&, StringView) noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> Flush(cvar::CommandContext&) noexcept {
    return Result<void>::Success();
}

constinit ConsoleCommand DynamicFlush =
    cvar::Command<&Flush>("log.dyntest.flush").Help("Flushes nothing");

constinit ConsoleCommand DynamicClash =
    cvar::Command<&Flush>("obj.dyntest.clash").Help("Clashes with a dynamic command");

constinit CVar<bool> CheatVar = cvar::Var("log.dyntest.easy", false).Help("Makes it easy").Cheat();

constexpr StringView RecordName = "obj.dyntest.record";
constexpr StringView RecordHelp = "Records the call";
constexpr StringView RecordUsage = "<text>";
constexpr StringView RecordCategory = "dyntestcat";
constexpr StringView CheatName = "cheat.dyntest.god";

DynamicCommandDefinition RecordDefinition(StringView name, uint32 flags) noexcept {
    DynamicCommandDefinition definition;
    definition.name = name;
    definition.help = RecordHelp;
    definition.category = RecordCategory;
    definition.usage = RecordUsage;
    definition.flags = flags;
    definition.invoke = &Record;
    return definition;
}

uint64 PublishedGeneration(const ConfigContext& context) noexcept {
    SharedPtr<const ConfigSnapshot> snapshot = context.Acquire();
    return snapshot ? snapshot->Generation() : 0;
}

bool HasCompletion(ConfigContext& context, Allocator& allocator, StringView name) noexcept {
    Array<StringView> names(allocator);
    if (!context.CompleteConsoleName(name, names)) {
        return false;
    }

    for (const StringView found : names) {
        if (found == name) {
            return true;
        }
    }

    return false;
}

// 콘솔 출력을 모으는 sink다(참조 계수 — 큐에 든 일이 쥔다). text는 sink의 버퍼를 가리킨다.
struct Transcript {
    struct Buffer final : ConsoleSink {
        explicit Buffer(Allocator& allocator) noexcept : text(allocator) {
        }

        Result<void> Write(StringView value) noexcept override {
            return text.TryAppend(value);
        }

        String text;
    };

    explicit Transcript(Allocator& allocator) noexcept
        : buffer(MakeBuffer(allocator)), text(buffer->text) {
    }

    static SharedPtr<Buffer> MakeBuffer(Allocator& allocator) noexcept {
        auto made = SharedPtr<Buffer>::TryMake(allocator, allocator);
        if (!made) {
            platform::Fatal("Transcript buffer allocation failed");
        }

        return Move(made.Value());
    }

    SharedPtr<ConsoleSink> Output() const noexcept {
        return buffer;
    }

    bool Contains(StringView needle) const noexcept {
        const bool found = text.View().Find(needle, StringComparison::CaseSensitive) != IndexNone;
        if (!found) {
            printf("transcript lacks '%.*s':\n%.*s", static_cast<int>(needle.ByteCount()),
                   needle.Data(), static_cast<int>(text.ByteCount()), text.Data());
        }

        return found;
    }

    SharedPtr<Buffer> buffer;
    String& text;
};

Result<ConsoleLineResult> Run(ConfigContext& context, Transcript& transcript,
                              StringView line) noexcept {
    return context.ExecuteConsoleLine(line, transcript.Output());
}

// 다른 스레드에서 콘솔 입력 줄들을 넣는다.
struct OffThreadLines {
    static constexpr usize MaxLines = 4;

    ConsoleInputPort port;
    SharedPtr<ConsoleSink> sink;
    StringView lines[MaxLines]{};
    ConsoleLineResult results[MaxLines]{};
    usize count = 0;
    bool ok = true;
};

void SubmitLines(void* raw) noexcept {
    auto& input = *static_cast<OffThreadLines*>(raw);
    for (usize index = 0; index < input.count; ++index) {
        auto result = input.port.Execute(input.lines[index], input.sink);
        input.ok = input.ok && static_cast<bool>(result);
        input.results[index] = result ? result.Value() : ConsoleLineResult::Unknown;
    }
}

bool RunOffThread(OffThreadLines& input) noexcept {
    platform::Thread thread;
    return thread.Start(&SubmitLines, &input) == platform::ThreadStatus::Success &&
           thread.Join() == platform::ThreadStatus::Success && input.ok;
}

// failAt번째 할당을 실패시키는 allocator다(0이면 실패시키지 않는다).
class FailingAllocator final : public Allocator {
public:
    explicit FailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        ++allocations;
        if (failAt != 0 && allocations == failAt) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;
    uint64 failAt = 0;

private:
    Allocator& inner_;
};

// 처리기 안에서 문맥을 다시 부르는 대상이다(CVR8b의 치트가 World를 만들고 없애며 처리기를 더하고
// 뺀다). spawned는 Spawn이 새 동적 명령에 더하는 처리기다.
struct Reentrant {
    explicit Reentrant(Allocator& allocator) noexcept : spawned(allocator) {
    }

    int32 calls = 0;
    Handler spawned;
};

constexpr StringView RemoveSelfName = "obj.dyntest.remove_self";
constexpr StringView SpawnName = "obj.dyntest.spawn";
constexpr StringView SpawnedName = "obj.dyntest.spawned";

DynamicCommandDefinition ReentrantDefinition(StringView name,
                                             DynamicCommandFunction invoke) noexcept {
    DynamicCommandDefinition definition;
    definition.name = name;
    definition.help = RecordHelp;
    definition.invoke = invoke;
    return definition;
}

// 실행 중인 명령에서 자기 처리기를 뺀다.
Result<void> RemoveSelf(cvar::CommandContext& context, StringView) noexcept {
    Reentrant* self = context.Target<Reentrant>();
    ++self->calls;
    return context.Config().RemoveCommandHandler(context.Command(), *self);
}

// 실행 중에 새 동적 명령을 더한다(Sync 5단계 도중의 즉시 게시).
Result<void> Spawn(cvar::CommandContext& context, StringView) noexcept {
    Reentrant* self = context.Target<Reentrant>();
    ++self->calls;
    return context.Config().AddCommandHandler(RecordDefinition(SpawnedName, 0), self->spawned);
}

} // namespace dynamic_command_test

namespace dynamic_command_tests_file {

using namespace rocks::config;
using namespace rocks::test::config;
using namespace dynamic_command_test;

// 처음 더하기는 등록하고 바로 게시한다(자동완성·`?`·cvar.find). 같은 정의 다시 더하기는 처리기만
// 늘고 게시하지 않으며, 같은 target·다른 정의·다른 이름 종류와 겹치면 AlreadyExists, 정의 규칙
// 위반은 InvalidArgument다. 초기화 전 문맥은 InvalidArgument·CheatsAllowed true다.
TEST(Config_DynamicCommandRegistration) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    Handler first(fixture.system);
    Handler second(fixture.system);
    REQUIRE(context.Register(DynamicFlush));
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.RemoveCommandHandler(RecordName, first));
        static_cast<void>(context.RemoveCommandHandler(RecordName, second));
        static_cast<void>(context.RemoveCommandHandler(DynamicClash.Name(), first));
    });

    const DynamicCommandDefinition record = RecordDefinition(RecordName, 0);
    const uint64 before = PublishedGeneration(context);
    REQUIRE(context.AddCommandHandler(record, first));
    const uint64 published = PublishedGeneration(context);
    CHECK(published > before);
    CHECK(HasCompletion(context, fixture.system, RecordName));

    // 같은 정의·다른 target은 처리기만 늘린다(게시 없음). 같은 target은 AlreadyExists다.
    REQUIRE(context.AddCommandHandler(record, second));
    CHECK(PublishedGeneration(context) == published);
    CHECK(context.AddCommandHandler(record, second).Error() == ErrorCode::AlreadyExists);
    CHECK(context.AddCommandHandler(record, first).Error() == ErrorCode::AlreadyExists);

    // 정의가 하나라도 다르면 AlreadyExists다.
    DynamicCommandDefinition changed = record;
    changed.help = "Other help";
    Handler third(fixture.system);
    CHECK(context.AddCommandHandler(changed, third).Error() == ErrorCode::AlreadyExists);
    changed = record;
    changed.category = "other";
    CHECK(context.AddCommandHandler(changed, third).Error() == ErrorCode::AlreadyExists);
    changed = record;
    changed.usage = "<other>";
    CHECK(context.AddCommandHandler(changed, third).Error() == ErrorCode::AlreadyExists);
    changed = record;
    changed.invoke = &RecordOther;
    CHECK(context.AddCommandHandler(changed, third).Error() == ErrorCode::AlreadyExists);
    if constexpr (!IsReleaseBuild) {
        changed = record;
        changed.flags = static_cast<uint32>(cvar::VarFlags::Cheat);
        CHECK(context.AddCommandHandler(changed, third).Error() == ErrorCode::AlreadyExists);
    }

    // `?`는 usage와 도움말, cvar.find는 이름·도움말·분류로 찾는다.
    Transcript transcript(fixture.system);
    auto explained = Run(context, transcript, "obj.dyntest.record ?");
    CHECK(explained && explained.Value() == ConsoleLineResult::Explained &&
          transcript.Contains("obj.dyntest.record (command <text>)\n  Records the call"));
    transcript.text.Clear();
    REQUIRE(Run(context, transcript, "cvar.find dyntestcat"));
    REQUIRE(context.Sync());
    CHECK(transcript.Contains("obj.dyntest.record (command)  Records the call"));

    // 정의 규칙 위반은 InvalidArgument다.
    char longName[cvar::MaxVarNameBytes + 2] = {};
    longName[0] = 'o';
    longName[1] = 'b';
    longName[2] = 'j';
    longName[3] = '.';
    for (usize index = 4; index < cvar::MaxVarNameBytes + 1; ++index) {
        longName[index] = 'a';
    }

    static char longHelp[cvar::MaxVarHelpBytes + 1];
    for (char& byte : longHelp) {
        byte = 'h';
    }

    char longCategory[cvar::MaxVarCategoryBytes + 1];
    for (char& byte : longCategory) {
        byte = 'c';
    }

    const char brokenUtf8[] = {'b', static_cast<char>(0xc3)};
    auto rejects = [&](const DynamicCommandDefinition& definition) noexcept {
        Handler target(fixture.system);
        auto added = context.AddCommandHandler(definition, target);
        return !added && added.Error() == ErrorCode::InvalidArgument &&
               !HasCompletion(context, fixture.system, definition.name);
    };
    DynamicCommandDefinition invalid = RecordDefinition("obj.dyntest.Upper", 0);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("zzz.dyntest.region", 0);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj", 0);
    CHECK(rejects(invalid));
    invalid = RecordDefinition(StringView(longName, cvar::MaxVarNameBytes + 1), 0);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.nohelp", 0);
    invalid.help = {};
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.longhelp", 0);
    invalid.help = StringView(longHelp, cvar::MaxVarHelpBytes + 1);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.longcategory", 0);
    invalid.category = StringView(longCategory, cvar::MaxVarCategoryBytes + 1);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.longusage", 0);
    invalid.usage = StringView(longHelp, cvar::MaxVarHelpBytes + 1);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.utf8help", 0);
    invalid.help = StringView(brokenUtf8, 2);
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.utf8usage", 0);
    invalid.usage = StringView(brokenUtf8, 2);
    CHECK(rejects(invalid));
    invalid =
        RecordDefinition("obj.dyntest.flags", static_cast<uint32>(cvar::VarFlags::Replicated));
    CHECK(rejects(invalid));
    invalid = RecordDefinition("obj.dyntest.noinvoke", 0);
    invalid.invoke = nullptr;
    CHECK(rejects(invalid));

    // 한도 끝값은 받는다.
    DynamicCommandDefinition edge =
        RecordDefinition(StringView(longName, cvar::MaxVarNameBytes), 0);
    edge.help = StringView(longHelp, cvar::MaxVarHelpBytes);
    edge.category = StringView(longCategory, cvar::MaxVarCategoryBytes);
    edge.usage = StringView(longHelp, cvar::MaxVarHelpBytes);
    Handler edgeTarget(fixture.system);
    REQUIRE(context.AddCommandHandler(edge, edgeTarget));
    REQUIRE(context.RemoveCommandHandler(edge.name, edgeTarget));

    // 설정 필드·핸들 명령·동적 변수와 같은 이름은 AlreadyExists다(반대 방향도).
    CHECK(context.AddCommandHandler(RecordDefinition("render.graph.immediate", 0), third).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(context.AddCommandHandler(RecordDefinition(DynamicFlush.Name(), 0), third).Error() ==
          ErrorCode::AlreadyExists);
    DynamicVarDefinition pool;
    pool.name = "stream.dyntest_pool";
    pool.help = "pool size";
    pool.type = ConsoleValueType::Int32;
    pool.defaultValue = "256";
    REQUIRE(context.RegisterDynamic(pool));
    CHECK(context.AddCommandHandler(RecordDefinition(pool.name, 0), third).Error() ==
          ErrorCode::AlreadyExists);
    pool.name = RecordName;
    CHECK(context.RegisterDynamic(pool).Error() == ErrorCode::AlreadyExists);
    REQUIRE(context.AddCommandHandler(RecordDefinition(DynamicClash.Name(), 0), first));
    CHECK(context.Register(DynamicClash).Error() == ErrorCode::AlreadyExists);
    // 같은 이름의 핸들로 동적 명령에 묶을 수 없다(BindCommand는 등록된 핸들 정의만 찾는다).
    CHECK(context.BindCommand(DynamicClash, third).Error() == ErrorCode::NotFound);

    // 초기화 전 문맥이다.
    auto blank = UniquePtr<ConfigContext>::TryMake(fixture.system, fixture.system, fixture.objects,
                                                   DevelopmentRules());
    REQUIRE(blank);
    CHECK(blank.Value()->AddCommandHandler(record, third).Error() == ErrorCode::InvalidArgument);
    CHECK(blank.Value()->RemoveCommandHandler(RecordName, third).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(blank.Value()->CheatsAllowed({}));
}

// 실행 대상은 처리기 목록의 마지막이다(인자는 이름 뒤 줄의 나머지 — 앞뒤 공백을 뗀다). 빼기는 목록
// 어디서든 하고, 다 빠져도 이름은 남아 입력을 `has no handler`로 거부한다(넣을 때·넣은 뒤 빠졌으면
// 실행 때). 처리기 실패는 출력에 남는다.
TEST(Config_DynamicCommandHandlerStack) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    Handler first(fixture.system);
    Handler second(fixture.system);
    Handler third(fixture.system);
    Handler failing(fixture.system);
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.RemoveCommandHandler(RecordName, first));
        static_cast<void>(context.RemoveCommandHandler(RecordName, second));
        static_cast<void>(context.RemoveCommandHandler(RecordName, third));
        static_cast<void>(context.RemoveCommandHandler("obj.dyntest.fail", failing));
    });

    const DynamicCommandDefinition record = RecordDefinition(RecordName, 0);
    REQUIRE(context.AddCommandHandler(record, first));
    REQUIRE(context.AddCommandHandler(record, second));
    REQUIRE(context.AddCommandHandler(record, third));
    Transcript transcript(fixture.system);
    auto queued = Run(context, transcript, "obj.dyntest.record   hello  world  ");
    CHECK(queued && queued.Value() == ConsoleLineResult::CommandQueued);
    CHECK(third.calls == 0);
    REQUIRE(context.Sync());
    CHECK(third.calls == 1 && first.calls == 0 && second.calls == 0);
    CHECK(third.arguments.View() == "hello  world" && third.command.View() == RecordName);
    CHECK(transcript.Contains("ran\n"));

    // 가운데 처리기를 빼도 실행 대상은 그대로다.
    REQUIRE(context.RemoveCommandHandler(RecordName, second));
    REQUIRE(Run(context, transcript, "obj.dyntest.record"));
    REQUIRE(context.Sync());
    CHECK(third.calls == 2 && third.arguments.View().IsEmpty() && second.calls == 0);

    // 마지막을 빼면 앞 처리기가 실행 대상이다.
    REQUIRE(context.RemoveCommandHandler(RecordName, third));
    REQUIRE(Run(context, transcript, "obj.dyntest.record x"));
    REQUIRE(context.Sync());
    CHECK(first.calls == 1 && first.arguments.View() == "x" && third.calls == 2);

    // 없는 처리기·이름·다른 종류의 이름은 NotFound다.
    CHECK(context.RemoveCommandHandler(RecordName, second).Error() == ErrorCode::NotFound);
    CHECK(context.RemoveCommandHandler("obj.dyntest.none", first).Error() == ErrorCode::NotFound);
    REQUIRE(context.Register(DynamicFlush));
    CHECK(context.RemoveCommandHandler(DynamicFlush.Name(), first).Error() == ErrorCode::NotFound);
    CHECK(context.RemoveCommandHandler("render.graph.immediate", first).Error() ==
          ErrorCode::NotFound);

    // 넣은 뒤 처리기가 빠지면 실행 때 거부한다.
    transcript.text.Clear();
    REQUIRE(Run(context, transcript, "obj.dyntest.record late"));
    REQUIRE(context.RemoveCommandHandler(RecordName, first));
    REQUIRE(context.Sync());
    CHECK(first.calls == 1 && transcript.Contains("obj.dyntest.record has no handler"));

    // 처리기가 없어도 이름은 남는다(`?`·자동완성). 입력은 넣을 때 거부한다.
    CHECK(HasCompletion(context, fixture.system, RecordName));
    auto explained = Run(context, transcript, "obj.dyntest.record ?");
    CHECK(explained && explained.Value() == ConsoleLineResult::Explained);
    transcript.text.Clear();
    auto rejected = Run(context, transcript, "obj.dyntest.record y");
    CHECK(rejected && rejected.Value() == ConsoleLineResult::Rejected &&
          transcript.Contains("obj.dyntest.record has no handler"));

    // 다시 더하면 다시 받는다(같은 정의 — 게시 없음).
    const uint64 published = PublishedGeneration(context);
    REQUIRE(context.AddCommandHandler(record, second));
    CHECK(PublishedGeneration(context) == published);
    REQUIRE(Run(context, transcript, "obj.dyntest.record z"));
    REQUIRE(context.Sync());
    CHECK(second.calls == 1 && second.arguments.View() == "z");

    // 처리기 실패는 그 입력의 출력에 남는다.
    DynamicCommandDefinition fail = RecordDefinition("obj.dyntest.fail", 0);
    fail.invoke = &Fail;
    REQUIRE(context.AddCommandHandler(fail, failing));
    transcript.text.Clear();
    REQUIRE(Run(context, transcript, "obj.dyntest.fail"));
    REQUIRE(context.Sync());
    CHECK(transcript.Contains("obj.dyntest.fail: command failed (InvalidArgument)"));
}

// 처음 더하기는 Sync 없이 다른 스레드 입구에 보인다(VD17). 입구는 처리기를 모르므로 처리기 없는
// 입력도 넣고, Sync 5단계가 거부한다.
TEST(Config_DynamicCommandFromAnotherThread) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    Handler first(fixture.system);
    auto cleanup = MakeScopeExit(
        [&]() noexcept { static_cast<void>(context.RemoveCommandHandler(RecordName, first)); });

    Transcript transcript(fixture.system);
    OffThreadLines input;
    input.port = context.MakeConsoleInputPort();
    input.sink = transcript.Output();
    REQUIRE(context.AddCommandHandler(RecordDefinition(RecordName, 0), first));
    input.lines[0] = "obj.dyntest.record a b";
    input.lines[1] = "obj.dyntest.none 1";
    input.lines[2] = "obj.dyntest.record ?";
    input.count = 3;
    REQUIRE(RunOffThread(input));
    CHECK(input.results[0] == ConsoleLineResult::CommandQueued);
    CHECK(input.results[1] == ConsoleLineResult::Unknown);
    CHECK(input.results[2] == ConsoleLineResult::CommandQueued);
    CHECK(first.calls == 0);
    REQUIRE(context.Sync());
    CHECK(first.calls == 1 && first.arguments.View() == "a b");
    CHECK(transcript.Contains("obj.dyntest.record (command <text>)"));

    REQUIRE(context.RemoveCommandHandler(RecordName, first));
    transcript.text.Clear();
    input.lines[0] = "obj.dyntest.record c";
    input.count = 1;
    input.ok = true;
    REQUIRE(RunOffThread(input));
    CHECK(input.results[0] == ConsoleLineResult::CommandQueued);
    REQUIRE(context.Sync());
    CHECK(first.calls == 1 && transcript.Contains("obj.dyntest.record has no handler"));
}

// 치트 동적 명령: 치트가 꺼지면 넣을 때(게임 lane·다른 스레드 입구)와 실행 때(큐 순서) 거부한다.
// 출시 빌드·출시 규칙에서는 더하기가 Unsupported다(치트 아닌 동적 명령은 받는다).
TEST(Config_DynamicCheatCommand) {
    {
        ConfigContextOptions options;
        options.releaseRules = true;
        ConfigFixture release(options);
        ConfigContext& context = release.Context();
        Handler target(release.system);
        CHECK(context.UsesReleaseRules());
        CHECK(
            context
                .AddCommandHandler(
                    RecordDefinition(CheatName, static_cast<uint32>(cvar::VarFlags::Cheat)), target)
                .Error() == ErrorCode::Unsupported);
        CHECK(!HasCompletion(context, release.system, CheatName));
        REQUIRE(context.AddCommandHandler(RecordDefinition(RecordName, 0), target));
        REQUIRE(context.RemoveCommandHandler(RecordName, target));
    }

    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    CHECK(!context.UsesReleaseRules());
    Handler god(fixture.system);
    const DynamicCommandDefinition cheat =
        RecordDefinition(CheatName, static_cast<uint32>(cvar::VarFlags::Cheat));
    if constexpr (IsReleaseBuild) {
        CHECK(context.AddCommandHandler(cheat, god).Error() == ErrorCode::Unsupported);
        return;
    }

    REQUIRE(context.AddCommandHandler(cheat, god));
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.RemoveCommandHandler(CheatName, god));
        static_cast<void>(cvar::CheatsEnabled.Clear());
        static_cast<void>(context.Sync());
    });

    Transcript transcript(fixture.system);
    REQUIRE(Run(context, transcript, "cheat.dyntest.god on"));
    REQUIRE(context.Sync());
    CHECK(god.calls == 1 && god.arguments.View() == "on");

    // 꺼지면 넣을 때 거부한다(도움말은 보인다).
    REQUIRE(cvar::CheatsEnabled.Set(false));
    REQUIRE(context.Sync());
    transcript.text.Clear();
    auto rejected = Run(context, transcript, "cheat.dyntest.god on");
    CHECK(rejected && rejected.Value() == ConsoleLineResult::Rejected &&
          transcript.Contains("cheat.dyntest.god is a cheat and cheats are disabled"));
    auto explained = Run(context, transcript, "cheat.dyntest.god ?");
    CHECK(explained && explained.Value() == ConsoleLineResult::Explained);
    OffThreadLines input;
    input.port = context.MakeConsoleInputPort();
    input.sink = transcript.Output();
    input.lines[0] = "cheat.dyntest.god on";
    input.count = 1;
    REQUIRE(RunOffThread(input));
    CHECK(input.results[0] == ConsoleLineResult::Rejected);
    REQUIRE(context.Sync());
    CHECK(god.calls == 1);

    // 넣은 뒤 치트가 꺼지면 실행 때 거부한다.
    REQUIRE(cvar::CheatsEnabled.Clear());
    REQUIRE(context.Sync());
    auto queued = Run(context, transcript, "cheat.dyntest.god off");
    CHECK(queued && queued.Value() == ConsoleLineResult::CommandQueued);
    REQUIRE(cvar::CheatsEnabled.Set(false));
    transcript.text.Clear();
    REQUIRE(context.Sync());
    CHECK(god.calls == 1 &&
          transcript.Contains("cheat.dyntest.god is a cheat and cheats are disabled"));

    // 다시 켜면 받는다.
    REQUIRE(cvar::CheatsEnabled.Clear());
    REQUIRE(context.Sync());
    REQUIRE(Run(context, transcript, "cheat.dyntest.god off"));
    REQUIRE(context.Sync());
    CHECK(god.calls == 2 && god.arguments.View() == "off");
}

// CheatsAllowed(scope)는 마지막 게시 snapshot의 Global 실효값 AND 범위 사슬에서 처음 만난 값이다
// (CheatsEnabled.Get(scope)는 범위 값이 이기는 읽기라 다르다). 없는 범위는 Global이다.
TEST(Config_CheatsAllowedScopes) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    if constexpr (IsReleaseBuild) {
        return;
    }

    auto world = context.CreateScope();
    REQUIRE(world);
    auto player = context.CreateScope(world.Value());
    REQUIRE(player);
    auto other = context.CreateScope();
    REQUIRE(other);
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.DestroyScope(player.Value()));
        static_cast<void>(context.DestroyScope(world.Value()));
        static_cast<void>(context.DestroyScope(other.Value()));
        static_cast<void>(cvar::CheatsEnabled.Clear());
        static_cast<void>(context.Sync());
    });

    REQUIRE(context.Sync());
    CHECK(context.CheatsAllowed({}) && context.CheatsAllowed(world.Value()) &&
          context.CheatsAllowed(player.Value()));

    // 범위가 끄면 그 범위와 자식이 거부다(게시 전에는 그대로다).
    REQUIRE(cvar::CheatsEnabled.Set(false, {.scope = world.Value()}));
    CHECK(context.CheatsAllowed(world.Value()));
    REQUIRE(context.Sync());
    CHECK(!context.CheatsAllowed(world.Value()) && !context.CheatsAllowed(player.Value()));
    CHECK(context.CheatsAllowed(other.Value()) && context.CheatsAllowed({}));

    // 자식 값이 먼저 만나는 값이다(Global이 켜져 있으면 다시 허용).
    REQUIRE(cvar::CheatsEnabled.Set(true, {.scope = player.Value()}));
    REQUIRE(context.Sync());
    CHECK(context.CheatsAllowed(player.Value()) && !context.CheatsAllowed(world.Value()));

    // Global이 꺼지면 범위가 켜도 거부다(읽기 값과 다르다).
    REQUIRE(cvar::CheatsEnabled.Set(false));
    REQUIRE(cvar::CheatsEnabled.Set(true, {.scope = world.Value()}));
    REQUIRE(context.Sync());
    CHECK(cvar::CheatsEnabled.Get(world.Value()) && !context.CheatsAllowed(world.Value()));
    CHECK(!context.CheatsAllowed(player.Value()) && !context.CheatsAllowed(other.Value()) &&
          !context.CheatsAllowed({}));

    // 파괴한 범위는 Global이다.
    REQUIRE(cvar::CheatsEnabled.Clear());
    REQUIRE(cvar::CheatsEnabled.Set(false, {.scope = other.Value()}));
    REQUIRE(context.Sync());
    CHECK(!context.CheatsAllowed(other.Value()));
    REQUIRE(context.DestroyScope(other.Value()));
    REQUIRE(context.Sync());
    CHECK(context.CheatsAllowed(other.Value()));
}

// 더하기 중 어느 할당이 실패해도 OutOfMemory이고 이름 공간·처리기 목록은 그대로다(다음 더하기가
// 처음부터 다시 된다). 처음 더하기와 처리기 더하기 둘 다 본다.
TEST(Config_DynamicCommandAllocationFailure) {
    constexpr uint64 MaxSteps = 256;
    ConfigFixture fixture(DevelopmentRules());
    FailingAllocator failing(fixture.system);
    auto made = UniquePtr<ConfigContext>::TryMake(fixture.system, failing, fixture.objects,
                                                  DevelopmentRules());
    REQUIRE(made);
    ConfigContext& context = *made.Value();
    REQUIRE(context.Initialize());
    REQUIRE(context.Sync());
    Handler first(fixture.system);
    Handler second(fixture.system);
    auto cleanup = MakeScopeExit([&]() noexcept {
        failing.failAt = 0;
        static_cast<void>(context.RemoveCommandHandler(RecordName, first));
        static_cast<void>(context.RemoveCommandHandler(RecordName, second));
    });

    const DynamicCommandDefinition record = RecordDefinition(RecordName, 0);
    bool added = false;
    uint64 failures = 0;
    for (uint64 step = 1; step <= MaxSteps && !added; ++step) {
        const uint64 generation = PublishedGeneration(context);
        failing.failAt = failing.allocations + step;
        auto result = context.AddCommandHandler(record, first);
        failing.failAt = 0;
        if (result) {
            added = true;
            break;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(PublishedGeneration(context) == generation);
        CHECK(!HasCompletion(context, fixture.system, RecordName));
        CHECK(context.RemoveCommandHandler(RecordName, first).Error() == ErrorCode::NotFound);
    }

    REQUIRE(added);
    CHECK(failures > 0);
    CHECK(HasCompletion(context, fixture.system, RecordName));

    // 처리기 더하기(목록 늘이기)의 실패도 목록을 그대로 둔다.
    bool stacked = false;
    for (uint64 step = 1; step <= MaxSteps && !stacked; ++step) {
        failing.failAt = failing.allocations + step;
        auto result = context.AddCommandHandler(record, second);
        failing.failAt = 0;
        if (result) {
            stacked = true;
            break;
        }

        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(context.RemoveCommandHandler(RecordName, second).Error() == ErrorCode::NotFound);
    }

    REQUIRE(stacked);
    Transcript transcript(fixture.system);
    REQUIRE(Run(context, transcript, "obj.dyntest.record q"));
    REQUIRE(context.Sync());
    CHECK(second.calls == 1 && first.calls == 0 && second.arguments.View() == "q");
}

// 처리기는 실행 중에 문맥을 다시 부를 수 있다: 자기 처리기를 빼면 그 실행은 끝나고 같은 Sync에 남은
// 같은 명령 줄은 `has no handler`로 거부된다. 새 동적 명령을 더하면 Sync 5단계 도중 바로 게시되고,
// 같은 Sync에 남은 다른 명령도 그대로 실행된다.
TEST(Config_DynamicCommandReentrancy) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    Reentrant remover(fixture.system);
    Reentrant spawner(fixture.system);
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.RemoveCommandHandler(RemoveSelfName, remover));
        static_cast<void>(context.RemoveCommandHandler(SpawnName, spawner));
        static_cast<void>(context.RemoveCommandHandler(SpawnedName, spawner.spawned));
    });

    REQUIRE(context.AddCommandHandler(ReentrantDefinition(RemoveSelfName, &RemoveSelf), remover));
    REQUIRE(context.AddCommandHandler(ReentrantDefinition(SpawnName, &Spawn), spawner));
    Transcript transcript(fixture.system);
    REQUIRE(Run(context, transcript, RemoveSelfName));
    REQUIRE(Run(context, transcript, SpawnName));
    REQUIRE(Run(context, transcript, RemoveSelfName));
    const uint64 generation = PublishedGeneration(context);
    CHECK(!HasCompletion(context, fixture.system, SpawnedName));
    REQUIRE(context.Sync());
    CHECK(remover.calls == 1 && spawner.calls == 1);
    CHECK(transcript.Contains("obj.dyntest.remove_self has no handler"));
    CHECK(context.RemoveCommandHandler(RemoveSelfName, remover).Error() == ErrorCode::NotFound);
    CHECK(PublishedGeneration(context) > generation);
    CHECK(HasCompletion(context, fixture.system, SpawnedName));

    // 실행 중에 더한 명령은 다음 입력부터 받는다.
    auto queued = Run(context, transcript, "obj.dyntest.spawned now");
    CHECK(queued && queued.Value() == ConsoleLineResult::CommandQueued);
    REQUIRE(context.Sync());
    CHECK(spawner.spawned.calls == 1 && spawner.spawned.arguments.View() == "now");
    CHECK(spawner.spawned.command.View() == SpawnedName);
}

// 이름으로 치트인지 묻는다(Docs/Design/GameNetworking 8.18절).
TEST(Config_HasCheatFlagSeesEveryKindOfName) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext unready(fixture.system, fixture.objects, DevelopmentRules());
    CHECK(!unready.HasCheatFlag(CheatName));
    ConfigContext& context = fixture.Context();
    Handler handler(fixture.system);
    REQUIRE(context.Register(DynamicFlush));
    REQUIRE(context.Register(CheatVar));
    REQUIRE(context.AddCommandHandler(RecordDefinition(RecordName, 0), handler));
    auto cleanup = MakeScopeExit([&]() noexcept {
        static_cast<void>(context.RemoveCommandHandler(RecordName, handler));
        static_cast<void>(context.RemoveCommandHandler(CheatName, handler));
    });
    // 이름의 앞부분이 아니라 등록한 표시로 본다.
    for (const StringView name :
         {StringView("log.dyntest.flush"), RecordName, CheatName, StringView("cheat.enabled"),
          StringView(""), StringView("log.dyntest.no_such_name")}) {
        CHECK(!context.HasCheatFlag(name));
    }

    if constexpr (!IsReleaseBuild) {
        CHECK(context.HasCheatFlag("log.dyntest.easy"));
        CHECK(!context.HasCheatFlag("log.dyntest.easy "));
        REQUIRE(context.AddCommandHandler(
            RecordDefinition(CheatName, static_cast<uint32>(cvar::VarFlags::Cheat)), handler));
        CHECK(context.HasCheatFlag(CheatName));
    }
}

// 줄을 낸 사람이 있는 sink다.
struct CallerSink final : ConsoleSink {
    Result<void> Write(StringView) noexcept override {
        return Result<void>::Success();
    }

    ObjectHandle Caller() const noexcept override {
        return caller;
    }

    ObjectHandle caller;
};

Result<void> KeepCaller(cvar::CommandContext& context, StringView) noexcept {
    *context.Target<ObjectHandle>() = context.Caller();
    return Result<void>::Success();
}

TEST(Config_CommandsKnowTheCallerOfTheirLine) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& context = fixture.Context();
    DynamicCommandDefinition definition = RecordDefinition(RecordName, 0);
    definition.invoke = &KeepCaller;
    ObjectHandle seen;
    REQUIRE(context.AddCommandHandler(definition, seen));
    auto cleanup = MakeScopeExit(
        [&]() noexcept { static_cast<void>(context.RemoveCommandHandler(RecordName, seen)); });
    auto sink = SharedPtr<CallerSink>::TryMake(fixture.system);
    REQUIRE(sink);
    sink.Value()->caller = ObjectHandle{.registry = 1, .slot = 7, .generation = 3};
    const ObjectHandle caller = sink.Value()->caller;
    REQUIRE((!caller.IsNull() && context.ExecuteConsoleLine(RecordName, sink.Value())));
    REQUIRE(context.Sync());
    CHECK(seen == caller);

    // 답할 곳이 없거나 말하지 않는 sink면 이 프로세스의 것이다.
    REQUIRE((context.ExecuteConsoleLine(RecordName, {}) && context.Sync()));
    CHECK(seen.IsNull());
    seen = caller;
    Transcript transcript(fixture.system);
    REQUIRE(Run(context, transcript, RecordName));
    REQUIRE(context.Sync());
    CHECK(seen.IsNull());
}

} // namespace dynamic_command_tests_file
