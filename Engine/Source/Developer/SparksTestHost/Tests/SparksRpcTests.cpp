#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 자기 기기에서 도는 RPC의 시험이다(Docs/Design/ScriptRuntime 58장). 소스를 컴파일해 session에서
// 돌리고 본문이 적은 글의 순서, 버린 까닭, 남은 버퍼를 본다. 엔진의 갈래와 시작 판정은 host가
// 정한다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_rpc_tests_file {

namespace {

constexpr StringView Schema = R"({
  "format": 1,
  "package": "Rocks",
  "module": "Engine",
  "types": [
    {
      "name": "Component",
      "id": "5a7e00000000000000000000000e0004",
      "kind": "object"
    },
    {
      "name": "ScriptableComponent",
      "id": "5a7e00000000000000000000000e0003",
      "kind": "object",
      "base": "Component",
      "scriptExtensible": true
    }
  ]
}
)";

constexpr StringView Library = R"(open class Base : ScriptableComponent {
    var Notes: Array<string> = [];

    fn Write(text: string) {
        Notes.Add(text);
    }

    @rpc(Server, Reliable) open fn Turn(value: int) {
        Write("base ${value}");
    }

    @rpc(OwnerClient) fn Low(value: int) {
        Write("low ${value}");
    }

    open fn Allowed(value: int): bool {
        return value < 0;
    }

    @rpc(Server, Validate: Allowed) fn Guarded(value: int) {
        Write("guarded ${value}");
    }
}
)";

constexpr StringView Program = R"(import Library;

enum Side {
    Left,
    Right,
}

struct Load {
    var Weight: int = 0;
    @net(MaxCount: 4, MaxElementBytes: 16) var Names: Array<string> = [];
}

class Door : Base {
    var Count: int = 0;
    var Network: bool = false;

    event Rang(value: int);

    var Bell: Door? = null;

    on Bell.Rang(value: int) {
        Write("rang ${value}");
        if (value == 100) {
            Server.Note(value);
        }
    }

    override fn Turn(value: int) {
        Write("door ${value}");
    }

    @rpc(Server) fn Note(value: int) {
        Write("note ${value}");
    }

    @rpc(AllClients, SkipOwner) fn Tell(text: string) {
        Write(text);
    }

    @rpc(Server) fn Loop(value: int) {
        Count = value;
        Server.Loop(value + 1);
    }

    @rpc(Server) fn Outer() {
        Write("outer");
        Server.Note(1);
        Write("outer end");
    }

    @rpc(Server) fn Ring(value: int) {
        emit Rang(value);
    }

    @rpc(Server) fn Quiet() {
    }

    @rpc(Server) fn Tick1() {
        Count += 1;
    }

    @rpc(Server)
    fn Many(flag: bool, name: string, items: Array<int>, load: Load, side: Side, half: float,
            peer: Door?) {
        Write("${flag} ${name} ${items.Count} ${items[0] ?? 0}");
        var word = load.Names[0] ?? "none";
        Write("${load.Weight} ${word} ${side == Side.Right} ${half}");
        Write("${peer != null}");
    }

    @rpc(Server) fn Needs(peer: Door) {
        Write("needs ${peer.Count}");
    }

    @rpc(Server) fn Lists(peers: Array<Door>) {
        Write("${peers.SlotCount} ${peers[0] == null}");
    }

    @rpc(Server) fn Break(value: int) {
        Write("break");
        Count = Math.Div(10, value);
    }

    fn Positive(value: int): bool {
        return value > 0;
    }

    fn Divides(value: int): bool {
        return Math.Div(10, value) > 0;
    }

    override fn Allowed(value: int): bool {
        return value > 5;
    }

    @rpc(Server, Validate: Positive, RateLimit: 5, Burst: 10) fn Checked(value: int) {
        Write("checked ${value}");
    }

    @rpc(Server, Validate: Divides) fn Divided(value: int) {
        Write("divided ${value}");
    }

    @rpc(Server) fn Source() {
        Network = FromNetwork;
        Write("source ${FromNetwork}");
    }

    // ---- 부르는 쪽 ----

    fn Listen(peer: Door) {
        Bell = peer;
    }

    fn Mixed() {
        Server.Note(1);
        emit Rang(2);
        Server.Note(3);
        Write("end");
    }

    fn Ask(value: int) {
        Server.Note(value);
    }

    async fn AskLater(value: int) {
        await NextTick();
        Server.Note(value);
    }

    fn AskTell(text: string) {
        AllClients.Tell(text);
    }

    fn AskBase() {
        Server.Turn(1);
        OwnerClient.Low(2);
    }

    fn AskLoop() {
        Server.Loop(1);
    }

    fn AskRing(value: int) {
        Server.Ring(value);
    }

    fn RingThenLoop() {
        emit Rang(100);
        Server.Loop(1);
    }

    fn AskOuter() {
        Server.Outer();
        Server.Note(2);
    }

    fn AskMany(peer: Door?) {
        var items = [7, 8];
        var load = Load(Weight: 3, Names: ["a"]);
        Server.Many(true, "first", items, load, Side.Right, 0.5, peer);
        items.Add(9);
        items[0] = 1;
        load.Weight = 4;
        load.Names[0] = "b";
        Count = items.Count + load.Weight + load.Names.Count;
    }

    fn AskNeeds(peer: Door) {
        Server.Needs(peer);
    }

    fn AskLists(peer: Door) {
        Server.Lists([peer, peer]);
    }

    fn AskBreak(times: int) {
        for (_ in 0..<times) {
            Server.Break(0);
        }
    }

    fn AskChecked(value: int) {
        Server.Checked(value);
    }

    fn AskDivided(value: int) {
        Server.Divided(value);
    }

    fn AskGuarded(value: int) {
        Server.Guarded(value);
    }

    fn AskSource() {
        Server.Source();
    }

    fn FloodQuiet(times: int) {
        for (_ in 0..<times) {
            Server.Quiet();
        }
    }

    fn Flood(times: int) {
        for (_ in 0..<times) {
            Server.Tick1();
        }
    }
}
)";

// RPC가 도는 곳과 시작을 기다리는 것을 정하는 host다. handle의 십의 자리가 같으면 한 루트다.
class RpcHost final : public VmHost {
public:
    explicit RpcHost(Allocator& allocator) noexcept
        : dead(allocator), waiting(allocator), pending(allocator), began(allocator) {
    }

    Result<VmHostBinding> Bind(const VmBindRequest&, StringBuilderBase&) noexcept override {
        VmHostBinding binding;
        binding.id = 1;
        return Result<VmHostBinding>::Success(binding);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0 && !Holds(dead, handle);
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    LoadState WatchLoad(uint64, bool, VmLoadOutcome&) noexcept override {
        return LoadState::NotRequest;
    }

    VmFaultKind GetContext(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind GetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind SetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind CallNative(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    bool RunsRpcHere(uint64 receiver, BytecodeRpcTarget target) noexcept override {
        CHECK(IsAlive(receiver));
        lastTarget = target;
        return here[static_cast<usize>(target)];
    }

    bool RpcWaits(uint64 receiver, uint64& root) noexcept override {
        constexpr uint64 RootSize = 10;
        root = receiver / RootSize * RootSize;
        if (Holds(waiting, receiver)) {
            return true;
        }

        return waitsFrom != 0 && ++asked >= waitsFrom;
    }

    bool IsPendingDestroy(uint64 handle) noexcept override {
        return Holds(pending, handle);
    }

    void BeginRpc(uint64 receiver, BytecodeRpcTarget) noexcept override {
        CHECK(!running);
        running = true;
        CHECK(began.TryPushBack(receiver));
    }

    void EndRpc() noexcept override {
        CHECK(running);
        running = false;
    }

    bool IsRpcFromNetwork() noexcept override {
        return running && fromNetwork;
    }

    void OnIgnored(const VmIgnoredSite& site) noexcept override {
        ++notices;
        CHECK((site.reason & VmRpcDropReason) != 0);
        CHECK(site.location.line != 0);
        noticed = static_cast<VmRpcDrop>(site.reason & ~VmRpcDropReason);
        noticedInstance = site.instance;
    }

    static bool Holds(const Array<uint64>& list, uint64 handle) noexcept {
        for (const uint64 entry : list) {
            if (entry == handle) {
                return true;
            }
        }

        return false;
    }

    Array<uint64> dead;
    Array<uint64> waiting;
    Array<uint64> pending;
    // 0이 아니면 이만큼째 물음부터 모두 기다린다.
    uint32 waitsFrom = 0;
    uint32 asked = 0;
    Array<uint64> began;
    bool here[static_cast<usize>(BytecodeRpcTarget::Count)] = {true, true, true};
    bool running = false;
    bool fromNetwork = false;
    BytecodeRpcTarget lastTarget = BytecodeRpcTarget::Count;
    uint32 notices = 0;
    VmRpcDrop noticed = VmRpcDrop::Count;
    uint64 noticedInstance = 0;
};

// 컴파일한 모듈 둘이다(Library와 그것을 쓰는 Main).
class Revision final {
public:
    explicit Revision(Allocator& allocator) noexcept
        : library(allocator), main(allocator), sources_(allocator), diagnostics_(allocator),
          compilation_(allocator, sources_) {
    }

    bool Build(StringView program, VmHost& host, CodeStrip strip = CodeStrip::None) noexcept {
        auto manifest =
            sources_.TryAdd("Game/SparksPackage.json5",
                            R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics_);
        auto base = sources_.TryAdd("Game/Library.spark", Library, diagnostics_);
        auto source = sources_.TryAdd("Game/Main.spark", program, diagnostics_);
        auto schema = sources_.TryAdd("Schema/Engine.sparkbind.json", Schema, diagnostics_);
        if (!manifest || !base || !source || !schema ||
            !compilation_.AddBindingSchema(schema.Value()) || !compilation_.SetCodeStrip(strip)) {
            return false;
        }

        auto package = compilation_.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto first = compilation_.AddModule(package.Value(), base.Value(), "Library.spark");
        auto second = compilation_.AddModule(package.Value(), source.Value(), "Main.spark");
        SystemAllocator memory;
        if (!first || !second || !compilation_.Check(diagnostics_) || diagnostics_.Count() != 0) {
            StringBuilder<1024> text(memory);
            static_cast<void>(AppendDiagnostics(text, sources_, diagnostics_));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        const BytecodeModule* libraryCode = compilation_.ModuleBytecode(first.Value());
        code = compilation_.ModuleBytecode(second.Value());
        VmLinkedModule* const links[] = {&library, &main};
        StringBuilder<256> reason(memory);
        if (libraryCode == nullptr || code == nullptr ||
            !LinkModule(*libraryCode, &host, library, reason) ||
            !LinkModule(*code, &host, main, reason) || !LinkImports(links, reason)) {
            reason.Append("\n");
            platform::WriteDiagnostic(reason.View().Data(), reason.View().ByteCount());
            return false;
        }

        return true;
    }

    VmLinkedModule library;
    VmLinkedModule main;
    const BytecodeModule* code = nullptr;

private:
    SourceSet sources_;
    DiagnosticList diagnostics_;
    Compilation compilation_;
};

class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept : Fixture(allocator, allocator) {
    }

    // values는 session과 실행이 쓰는 allocator다(할당 실패 시험).
    Fixture(Allocator& allocator, Allocator& values) noexcept
        : host(allocator), first(allocator), second(allocator), session(values, &host),
          notes_(allocator) {
    }

    ~Fixture() noexcept {
        CHECK(!host.running);
        CHECK(session.CloseSession());
        CHECK(session.WaitingRpcCount() == 0);
        CHECK(session.Execution().LiveBuffers() == 0);
        CHECK(session.Execution().LiveBytes() == 0);
    }

    bool Build(CodeStrip strip = CodeStrip::None, StringView program = Program) noexcept {
        now = &first;
        return first.Build(program, host, strip) && session.AddModule(first.library) &&
               session.AddModule(first.main);
    }

    bool Reload(StringView program,
                VmReloadExecutions executions = VmReloadExecutions::Cancel) noexcept {
        if (!second.Build(program, host)) {
            return false;
        }

        SystemAllocator memory;
        VmReloadPlan plan(memory);
        StringBuilder<256> reason(memory);
        const VmReloadModule modules[] = {{&first.library, &second.library},
                                          {&first.main, &second.main}};
        now = &second;
        return session.PlanReload(modules, executions, plan, reason) && session.ApplyReload(plan);
    }

    uint32 Create(uint64 handle, bool enabled = true) noexcept {
        uint32 at = 0;
        while (now->code->String(now->code->classes[at].name) != "Door") {
            ++at;
        }

        VmCallResult init;
        auto made = session.CreateInstance(handle, now->main, at, init);
        CHECK(made && init.outcome == VmOutcome::Returned);
        if (!made) {
            return NoBytecodeIndex;
        }

        if (enabled) {
            CHECK(session.RunHook(made.Value(), BytecodeHookKind::Enable, {}, {}));
        }

        return made.Value();
    }

    Result<VmCallResult> Try(uint64 handle, StringView name, Span<const uint64> scalars = {},
                             Span<const uint64> refs = {},
                             Span<VmBuffer* const> buffers = {}) noexcept {
        uint32 function = 0;
        while (function < now->code->functions.Size()) {
            const StringView full = now->code->String(now->code->functions[function].name);
            if (full.StartsWith("Door.") && full.SliceBytes(5, full.ByteCount() - 5) == name) {
                break;
            }

            ++function;
        }

        CHECK(function < now->code->functions.Size());
        return session.Call(session.Find(handle), now->main, function, scalars, refs, buffers);
    }

    bool Run(uint64 handle, StringView name, Span<const uint64> scalars = {},
             Span<const uint64> refs = {}) noexcept {
        auto called = Try(handle, name, scalars, refs);
        return called && called.Value().outcome == VmOutcome::Returned && !called.Value().skipped;
    }

    bool Run(uint64 handle, StringView name, uint64 value) noexcept {
        return Run(handle, name, Span<const uint64>(&value, 1));
    }

    // handle의 Notes를 `; `로 이은 글이다. 다르면 실제 값을 알린다.
    bool Notes(uint64 handle, StringView expected) noexcept {
        notes_.Clear();
        const VmBuffer* list = Field(handle, "Notes").Buffer();
        for (uint32 at = 0; list != nullptr && at < list->count; ++at) {
            const uint64 item = reinterpret_cast<const uint64*>(list->Bytes())[at];
            const VmBuffer* text = reinterpret_cast<const VmBuffer*>(static_cast<usize>(item));
            notes_.Append(at == 0 ? "" : "; ").Append(VmStringOf(text));
        }

        if (notes_.View() == expected) {
            return true;
        }

        notes_.Append(" is not ").Append(expected).Append("\n");
        platform::WriteDiagnostic(notes_.View().Data(), notes_.View().ByteCount());
        return false;
    }

    // Door의 함수다(손으로 고친 bytecode의 시험).
    BytecodeFunction& Function(StringView name) noexcept {
        auto& functions = const_cast<BytecodeModule*>(now->code)->functions;
        usize at = 0;
        while (at + 1 < functions.Size() && now->code->String(functions[at].name) != name) {
            ++at;
        }

        CHECK(now->code->String(functions[at].name) == name);
        return functions[at];
    }

    int64 Count(uint64 handle) noexcept {
        return static_cast<int64>(Field(handle, "Count").slots[0]);
    }

    // 그 까닭으로 적힌 위치들의 횟수다.
    uint64 Dropped(VmRpcDrop reason) const noexcept {
        uint64 count = 0;
        for (const VmIgnoredSite& site : session.IgnoredSites()) {
            count +=
                site.reason == (VmRpcDropReason | static_cast<uint32>(reason)) ? site.count : 0;
        }

        return count;
    }

    RpcHost host;
    Revision first;
    Revision second;
    Revision* now = nullptr;
    VmSession session;

private:
    VmValueView Field(uint64 handle, StringView field) noexcept {
        SystemAllocator memory;
        Array<VmValueChild> fields(memory);
        CHECK(VmInstanceFields(session, handle, fields));
        for (const VmValueChild& child : fields) {
            if (child.name.View() == field) {
                return child.value;
            }
        }

        CHECK(false);
        return VmValueView();
    }

    StringBuilder<1024> notes_;
};

constexpr uint64 Front = 11;
constexpr uint64 Side = 12; // Front와 한 루트
constexpr uint64 Far = 21;
// 큐가 담는 수다. 기다리는 것이 하나 있으면 마지막 호출이 넘친다.
constexpr uint64 FloodLimit = VmSession::MaxQueuedItems;

// text의 from을 모두 to로 바꿔 out에 쓴다.
void Replace(StringBuilderBase& out, StringView text, StringView from, StringView to) noexcept {
    usize start = 0;
    uint32 found = 0;
    for (usize at = 0; at + from.ByteCount() <= text.ByteCount();) {
        if (text.SliceBytes(at, from.ByteCount()) != from) {
            ++at;
            continue;
        }

        out.Append(text.SliceBytes(start, at - start)).Append(to);
        at += from.ByteCount();
        start = at;
        ++found;
    }

    out.Append(text.SliceBytes(start, text.ByteCount() - start));
    CHECK(found > 0);
}

// Note의 매개변수를 float로 바꾼 Program이다.
void WithFloatNote(StringBuilderBase& out, Allocator& allocator) noexcept {
    StringBuilder<8192> from(allocator);
    from.Append(Program);
    const StringView changes[][2] = {
        {"fn Note(value: int)", "fn Note(value: float)"},
        {"Server.Note(value)", "Server.Note(float(value))"},
        {"Server.Note(1)", "Server.Note(1.0)"},
        {"Server.Note(2)", "Server.Note(2.0)"},
        {"Server.Note(3)", "Server.Note(3.0)"},
    };
    for (const auto& change : changes) {
        StringBuilder<8192> to(allocator);
        Replace(to, from.View(), change[0], change[1]);
        from.Clear();
        from.Append(to.View());
    }

    out.Append(from.View());
}

// Note가 RPC가 아닌 Program이다. 부르는 쪽도 접두를 뗀다.
void WithPlainNote(StringBuilderBase& out, Allocator& allocator) noexcept {
    StringBuilder<8192> to(allocator);
    Replace(to, Program, "@rpc(Server) fn Note(", "fn Note(");
    Replace(out, to.View(), "Server.Note(", "Note(");
}

} // namespace

TEST(SparksRpc_BodiesRunInCallOrderAfterTheCaller) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    const uint64 self[] = {Front};
    CHECK(fixture.Run(Front, "Listen", {}, self));
    CHECK(fixture.Run(Front, "Mixed"));
    CHECK(fixture.Notes(Front, "end; note 1; rang 2; note 3"));
    CHECK(fixture.session.Deliveries().Size() == 3);

    // RPC 안에서 부른 것은 앞서 부른 것 뒤에 선다.
    static_cast<void>(fixture.Create(Far));
    CHECK(fixture.Run(Far, "AskOuter"));
    CHECK(fixture.Notes(Far, "outer; outer end; note 2; note 1"));
    CHECK((fixture.host.notices == 0 && fixture.session.DroppedRpcs() == 0));
}

TEST(SparksRpc_BodyFollowsTheReceiversClass) {
    // 재정의한 본문이 돌고, 다른 모듈의 기반 클래스가 선언한 RPC도 돈다. 대상은 기반 선언의 것이다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "AskBase"));
    CHECK(fixture.Notes(Front, "door 1; low 2"));
    CHECK(fixture.host.lastTarget == BytecodeRpcTarget::OwnerClient);
}

TEST(SparksRpc_DisabledReceiverStillRuns) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front, false));
    const uint64 self[] = {Front};
    CHECK(fixture.Run(Front, "Listen", {}, self));
    CHECK(fixture.Run(Front, "Mixed"));
    CHECK(fixture.Notes(Front, "end; note 1; note 3"));
}

TEST(SparksRpc_ArgumentsKeepTheValueOfTheCall) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    static_cast<void>(fixture.Create(Far));
    const uint64 peer[] = {Far};
    const uint64 none[] = {0};
    CHECK(fixture.Run(Front, "AskMany", {}, peer));
    CHECK(fixture.Notes(Front, "true first 2 7; 3 a true 0.5; true"));
    // 기다린 것도 부를 때의 값이다.
    REQUIRE(fixture.host.waiting.TryPushBack(Far));
    CHECK(fixture.Run(Far, "AskMany", {}, none));
    CHECK(fixture.Notes(Far, ""));
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(Far, "true first 2 7; 3 a true 0.5; false"));
}

TEST(SparksRpc_DeadArgumentsOfLateCalls) {
    // 늦게 도는 호출의 죽은 객체는 null이다. `?` 없는 매개변수면 호출을 버린다. 목록 안의 것은 읽을
    // 때 null이다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    static_cast<void>(fixture.Create(Far));
    const uint64 peer[] = {Far};
    CHECK(fixture.Run(Front, "AskNeeds", {}, peer));
    CHECK(fixture.Notes(Front, "needs 0"));
    static_cast<void>(fixture.Create(Side));
    REQUIRE(fixture.host.waiting.TryPushBack(Side));
    CHECK(fixture.Run(Side, "AskMany", {}, peer));
    CHECK(fixture.Run(Side, "AskNeeds", {}, peer));
    CHECK(fixture.Run(Side, "AskLists", {}, peer));
    CHECK(fixture.session.WaitingRpcCount() == 3);
    REQUIRE(fixture.host.dead.TryPushBack(Far));
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(Side, "true first 2 7; 3 a true 0.5; false; 2 true"));
    CHECK(fixture.Dropped(VmRpcDrop::ArgumentGone) == 1);
    CHECK((fixture.session.DroppedRpcs() == 1 && fixture.host.notices == 1));
    CHECK(
        (fixture.host.noticed == VmRpcDrop::ArgumentGone && fixture.host.noticedInstance == Side));
}

TEST(SparksRpc_CascadeLimitStopsCallsThatCallAgain) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "AskLoop"));
    // 마지막 본문은 필드를 쓰는 데서 멈춘다. `Changed`도 다음 깊이의 항목이다.
    CHECK(fixture.host.began.Size() == VmSession::MaxCascadeDepth);
    CHECK(fixture.Count(Front) == VmSession::MaxCascadeDepth - 1);
    REQUIRE(fixture.session.Faults().Size() == 1);
    CHECK(fixture.session.Faults()[0].kind == VmFaultKind::CascadeLimit);
    CHECK(fixture.session.QueuedCount() == 0);

    // 기다린 호출은 새 연쇄다. 도는 동안 부른 것도 같은 자리에서 끝까지 간다.
    static_cast<void>(fixture.Create(Far));
    static_cast<void>(fixture.Create(Far + 1));
    REQUIRE(fixture.host.waiting.TryPushBack(Far));
    CHECK(fixture.Run(Far, "AskLoop"));
    CHECK(fixture.Run(Far + 1, "Ask", 5));
    CHECK((fixture.session.WaitingRpcCount() == 2 && fixture.Count(Far) == 0));
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Count(Far) == VmSession::MaxCascadeDepth - 1);
    CHECK(fixture.Notes(Far + 1, "note 5"));
    CHECK((fixture.session.WaitingRpcCount() == 0 && fixture.session.QueuedCount() == 0));

    // 깊은 데서 기다리게 된 호출도 앞 진입의 깊이를 이어받지 않는다.
    constexpr uint32 Deep = 10;
    static_cast<void>(fixture.Create(Front + 100));
    fixture.host.waitsFrom = Deep;
    CHECK(fixture.Run(Front + 100, "AskLoop"));
    CHECK(fixture.Count(Front + 100) == Deep - 1);
    CHECK(fixture.session.WaitingRpcCount() == 1);
    fixture.host.waitsFrom = 0;
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Count(Front + 100) == Deep - 1 + VmSession::MaxCascadeDepth - 1);
}

TEST(SparksRpc_CascadeLimitDropsWaitingCallsOfTheChain) {
    // 연쇄가 상한을 넘으면 같은 연쇄에서 부르고 기다리는 것도 버린다(큐와 같다).
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    static_cast<void>(fixture.Create(Far));
    REQUIRE(fixture.host.waiting.TryPushBack(Far));
    CHECK(fixture.Run(Far, "AskTell", {}, {}) == false); // 인자가 모자란 호출은 거부다
    CHECK(fixture.Run(Far, "AskLoop"));
    CHECK(fixture.session.WaitingRpcCount() == 1);
    CHECK(fixture.Run(Front, "AskLoop"));
    CHECK(fixture.session.WaitingRpcCount() == 1); // 다른 연쇄다

    // Front의 이벤트를 들은 Other가 기다리는 호출을 남기고, 같은 연쇄가 상한을 넘는다.
    constexpr uint64 Other = Far + 10;
    static_cast<void>(fixture.Create(Other));
    CHECK(fixture.Run(Other, "Listen", {}, Span<const uint64>(&Front, 1)));
    REQUIRE(fixture.host.waiting.TryPushBack(Other));
    CHECK(fixture.Run(Front, "RingThenLoop"));
    CHECK(fixture.Notes(Other, "rang 100"));
    CHECK(fixture.session.WaitingRpcCount() == 1);
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(Other, "rang 100"));
}

TEST(SparksRpc_WaitingCallsFinishTheirEffectsInOrder) {
    // 기다린 호출 하나가 낸 이벤트는 다음 호출보다 먼저 온다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "Listen", {}, Span<const uint64>(&Front, 1)));
    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    CHECK(fixture.Run(Front, "AskRing", 1));
    CHECK(fixture.Run(Front, "Ask", 2));
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(Front, "rang 1; note 2"));
}

TEST(SparksRpc_QueueLimitCountsWaitingCalls) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    static_cast<void>(fixture.Create(Far));
    VmSessionBudgets budgets;
    budgets.fragmentInstructions = uint64(1) << 32;
    CHECK(fixture.session.SetBudgets(budgets));
    REQUIRE(fixture.host.waiting.TryPushBack(Far));
    CHECK(fixture.Run(Far, "Ask", 1));
    auto flooded = fixture.Try(Front, "FloodQuiet", Span<const uint64>(&FloodLimit, 1));
    REQUIRE(flooded);
    CHECK(flooded.Value().outcome == VmOutcome::Faulted);
    CHECK(flooded.Value().fault.kind == VmFaultKind::BudgetExceeded);
    // 한 단계는 정한 수만 전달하고 나머지는 다음 단계로 간다. 기다리게 된 것도 하나로 센다.
    constexpr uint32 Delivered = VmSession::MaxDeliveriesPerPhase - 1;
    CHECK(fixture.host.began.Size() == Delivered);
    CHECK(fixture.session.QueuedCount() == VmSession::MaxQueuedItems - 1 - Delivered);
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    // 기다리던 것이 이월한 것보다 먼저다.
    REQUIRE(fixture.host.began.Size() == Delivered + VmSession::MaxDeliveriesPerPhase);
    CHECK(fixture.host.began[Delivered] == Far);
}

TEST(SparksRpc_CallsWaitForTheStartOfTheirRoot) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    constexpr uint64 Handles[] = {Front, Side, Far};
    for (const uint64 handle : Handles) {
        static_cast<void>(fixture.Create(handle));
    }

    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    CHECK(fixture.Run(Side, "Ask", 1)); // 앞에 기다리는 것이 없다
    CHECK(fixture.Notes(Side, "note 1"));
    CHECK(fixture.Run(Front, "Ask", 2));
    CHECK(fixture.Run(Side, "Ask", 3)); // 준비됐어도 앞의 것 뒤에 선다
    CHECK(fixture.Run(Front, "Ask", 4));
    CHECK(fixture.Run(Far, "Ask", 5)); // 다른 루트는 기다리지 않는다
    CHECK(fixture.Notes(Far, "note 5"));
    CHECK(fixture.session.WaitingRpcCount() == 3);

    // 아직이면 그대로다.
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.session.WaitingRpcCount() == 3);
    CHECK((fixture.Notes(Front, "") && fixture.Notes(Side, "note 1")));

    // 뒤의 것이 기다리면 거기서 멈춘다.
    fixture.host.waiting.Clear();
    REQUIRE(fixture.host.waiting.TryPushBack(Side));
    fixture.host.began.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK((fixture.session.WaitingRpcCount() == 2 && fixture.Notes(Front, "note 2")));
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK((fixture.Notes(Front, "note 2; note 4") && fixture.Notes(Side, "note 1; note 3")));
    REQUIRE(fixture.host.began.Size() == 3);
    CHECK((fixture.host.began[0] == Front && fixture.host.began[1] == Side &&
           fixture.host.began[2] == Front));

    // 목록이 비면 바로 돈다. 빈 목록은 단계를 열지 않는다(앞 기록이 남는다).
    CHECK(fixture.Run(Front, "Ask", 6));
    CHECK(fixture.Notes(Front, "note 2; note 4; note 6"));
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.session.Deliveries().Size() == 1);
    CHECK(fixture.host.notices == 0);
}

TEST(SparksRpc_WaitingCallsHaveALimit) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    constexpr uint64 Handles[] = {Front, Far};
    for (const uint64 handle : Handles) {
        static_cast<void>(fixture.Create(handle));
        REQUIRE(fixture.host.waiting.TryPushBack(handle));
    }

    CHECK(fixture.Run(Front, "Flood", VmSession::MaxWaitingRpcsPerRoot + 2));
    CHECK(fixture.session.WaitingRpcCount() == VmSession::MaxWaitingRpcsPerRoot);
    CHECK(fixture.Dropped(VmRpcDrop::TooManyWaiting) == 2);
    CHECK((fixture.host.notices == 1 && fixture.session.DroppedRpcs() == 2));
    CHECK(fixture.Run(Far, "Ask", 1)); // 루트마다다
    CHECK(fixture.session.WaitingRpcCount() == VmSession::MaxWaitingRpcsPerRoot + 1);
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(
        (fixture.Count(Front) == VmSession::MaxWaitingRpcsPerRoot && fixture.Notes(Far, "note 1")));
}

TEST(SparksRpc_ReceiversThatAreGoneDropTheCall) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    const uint32 front = fixture.Create(Front);
    static_cast<void>(fixture.Create(Side));
    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    CHECK(fixture.Run(Front, "Ask", 1));
    CHECK(fixture.Run(Side, "Ask", 2));
    CHECK(fixture.session.Detach(front));
    // 떼어진 것은 기다리지 않으므로 뒤를 막지 않는다.
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK((fixture.Notes(Side, "note 2") && fixture.session.WaitingRpcCount() == 0));
    CHECK((fixture.Dropped(VmRpcDrop::ReceiverGone) == 1 && fixture.host.notices == 1));

    // 파괴를 기다리는 것도 돌지 않는다.
    REQUIRE(fixture.host.waiting.TryPushBack(Side));
    CHECK(fixture.Run(Side, "Ask", 3));
    REQUIRE(fixture.host.pending.TryPushBack(Side));
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK((fixture.Notes(Side, "note 2") && fixture.session.WaitingRpcCount() == 0));
    CHECK(fixture.Dropped(VmRpcDrop::ReceiverGone) == 2);

    // 본문이 거듭 실패하면 instance가 격리되고 남은 호출을 버린다.
    static_cast<void>(fixture.Create(Far));
    const uint64 times = 5;
    CHECK(fixture.Run(Far, "AskBreak", times));
    CHECK(fixture.Notes(Far, "break; break; break"));
    CHECK(fixture.Dropped(VmRpcDrop::ReceiverGone) == 4);
    REQUIRE(fixture.session.Faults().Size() == 1);
    CHECK(fixture.session.Faults()[0].count == 3);
}

TEST(SparksRpc_CallsThatDoNotRunHereAreNoted) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    fixture.host.here[static_cast<usize>(BytecodeRpcTarget::Server)] = false;
    CHECK(fixture.Run(Front, "Flood", 3));
    CHECK((fixture.Count(Front) == 0 && fixture.Dropped(VmRpcDrop::NotSent) == 3));
    CHECK((fixture.host.notices == 1 && fixture.session.IgnoredSites().Size() == 1));
    CHECK((fixture.host.noticedInstance == Front && fixture.session.DroppedRpcs() == 3));
    CHECK(fixture.Run(Front, "AskBase")); // 대상마다 host가 정한다
    CHECK(fixture.Notes(Front, "low 2"));
}

TEST(SparksRpc_BodyMissingFromTheBuild) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(CodeStrip::Server));
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "AskBase"));
    CHECK(fixture.Notes(Front, "low 2"));
    CHECK(fixture.Dropped(VmRpcDrop::BodyNotInBuild) == 1);
    CHECK((fixture.session.Faults().IsEmpty() && fixture.host.began.Size() == 1));
}

TEST(SparksRpc_ValidationOnlyWarnsInDevelopmentBuilds) {
    // 거짓이거나 실패해도 본문은 돈다. 출시 빌드는 검사하지 않는다.
#if ROCKS_BUILD_RELEASE
    constexpr uint64 Warned = 0;
#else
    constexpr uint64 Warned = 1;
#endif
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "AskChecked", 1));
    CHECK((fixture.Notes(Front, "checked 1") && fixture.host.notices == 0));
    CHECK(fixture.Run(Front, "AskChecked", uint64(0)));
    CHECK(fixture.Notes(Front, "checked 1; checked 0"));
    CHECK(fixture.Dropped(VmRpcDrop::RefusedByValidate) == Warned);
    CHECK(fixture.session.DroppedRpcs() == 0); // 본문이 돌았다

    // 검증 함수의 실패는 격리 횟수에 들지 않는다.
    static_cast<void>(fixture.Create(Far));
    for (uint32 time = 0; time < 5; ++time) {
        CHECK(fixture.Run(Far, "AskDivided", uint64(0)));
    }

    CHECK(fixture.Notes(Far, "divided 0; divided 0; divided 0; divided 0; divided 0"));
    CHECK(fixture.session.Faults().Size() == Warned);

    // 재정의한 검증 함수를 부른다.
    static_cast<void>(fixture.Create(Side));
    CHECK(fixture.Run(Side, "AskGuarded", 6));
    CHECK(fixture.Dropped(VmRpcDrop::RefusedByValidate) == Warned);
    CHECK(fixture.Run(Side, "AskGuarded", 4));
    CHECK(fixture.Dropped(VmRpcDrop::RefusedByValidate) == 2 * Warned);
    CHECK(fixture.Notes(Side, "guarded 6; guarded 4"));
}

TEST(SparksRpc_FromNetworkAsksTheHost) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    CHECK(fixture.Run(Front, "AskSource"));
    fixture.host.fromNetwork = true;
    CHECK(fixture.Run(Front, "AskSource"));
    CHECK(fixture.Notes(Front, "source false; source true"));
}

TEST(SparksRpc_ReloadRunsTheNewBody) {
    // 부른 뒤에 바뀐 본문을 돌린다. 매개변수의 타입이나 struct의 배치가 바뀌었거나 RPC가 없어졌으면
    // 앞 값의 뜻이 달라지므로 버린다.
    struct Case {
        StringView from;
        StringView to;
        StringView call;
        StringView notes;
        uint64 dropped;
    };
    const Case cases[] = {
        {"Write(\"note ${value}\")", "Write(\"new ${value}\")", "Ask", "new 9", 0},
        {"fn Note(value: int)", "fn Note(value: float)", "Ask", "", 1},
        {"@rpc(Server) fn Note(", "fn Note(", "Ask", "", 1},
        {"var Weight: int = 0;", "var Weight: int = 0; var More: int = 1;", "AskMany", "", 1},
        {"var Count: int = 0;", "var Count: int = 0; var More: int = 1;", "AskMany",
         "true first 2 7; 3 a true 0.5; true", 0},
    };
    for (const Case& entry : cases) {
        SystemAllocator allocator;
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        static_cast<void>(fixture.Create(Front));
        REQUIRE(fixture.host.waiting.TryPushBack(Front));
        const uint64 value[] = {9};
        const uint64 self[] = {Front};
        const bool many = entry.call == "AskMany";
        CHECK(fixture.Run(Front, entry.call,
                          many ? Span<const uint64>() : Span<const uint64>(value),
                          many ? Span<const uint64>(self) : Span<const uint64>()));
        CHECK(fixture.session.WaitingRpcCount() == 1);
        StringBuilder<8192> whole(allocator);
        if (entry.to == "fn Note(") {
            WithPlainNote(whole, allocator);
        } else if (entry.to == "fn Note(value: float)") {
            WithFloatNote(whole, allocator);
        } else {
            Replace(whole, Program, entry.from, entry.to);
        }

        REQUIRE(fixture.Reload(whole.View()));
        CHECK(fixture.session.WaitingRpcCount() == 1);
        CHECK(fixture.session.References(fixture.first.main));
        fixture.host.waiting.Clear();
        CHECK(fixture.session.RunWaitingRpcs());
        CHECK(fixture.Notes(Front, entry.notes));
        CHECK(fixture.Dropped(VmRpcDrop::SignatureChanged) == entry.dropped);
        CHECK(!fixture.session.References(fixture.first.main));
    }
}

TEST(SparksRpc_CallsOfKeptExecutionsMatchTheNewClass) {
    // reload가 남긴 옛 실행이 부르면 새 본문이 돈다. 부른 쪽이 알던 매개변수가 새 것과 다르거나
    // RPC가 없어졌으면 버린다. 옛 실행이 만든 정수를 실수로 읽으면 안 된다.
    enum class Change : uint8 {
        Body,
        Parameter,
        Removed,
        Count
    };
    for (uint32 change = 0; change < static_cast<uint32>(Change::Count); ++change) {
        SystemAllocator allocator;
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        static_cast<void>(fixture.Create(Front));
        const uint64 value[] = {9};
        auto called = fixture.Try(Front, "AskLater", value);
        REQUIRE((called && called.Value().outcome == VmOutcome::Suspended));
        StringBuilder<8192> whole(allocator);
        switch (static_cast<Change>(change)) {
        case Change::Body:
            Replace(whole, Program, "Write(\"note ${value}\")", "Write(\"new ${value}\")");
            break;
        case Change::Parameter:
            WithFloatNote(whole, allocator);
            break;
        default:
            WithPlainNote(whole, allocator);
            break;
        }

        const bool same = static_cast<Change>(change) == Change::Body;
        REQUIRE(fixture.Reload(whole.View(), VmReloadExecutions::Keep));
        constexpr double Step = 1.0 / 60.0;
        CHECK(fixture.session.Advance(Step, Step));
        CHECK(fixture.session.Advance(Step, Step));
        CHECK(fixture.Notes(Front, same ? "new 9" : ""));
        CHECK(fixture.Dropped(VmRpcDrop::SignatureChanged) == (same ? 0 : 1));
        CHECK(fixture.session.DroppedRpcs() == (same ? 0 : 1));
        CHECK(fixture.session.Faults().IsEmpty());
        CHECK(!fixture.session.References(fixture.first.main));
    }
}

TEST(SparksRpc_MismatchedFunctionsDoNotRun) {
    // 형태 표기와 함수가 어긋난 bytecode다. 한 호출의 잘못이 전달 전체를 멈추지 않는다.
    constexpr usize Scalars = static_cast<usize>(BytecodeBank::Scalar);
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    fixture.Function("Door.Positive").parameters[Scalars] = 2;
    CHECK(fixture.Run(Front, "AskChecked", uint64(0)));
    CHECK(fixture.Notes(Front, "checked 0"));
    CHECK(fixture.Dropped(VmRpcDrop::RefusedByValidate) ==
          0); // 맞지 않는 검증 함수는 부르지 않는다

    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    CHECK(fixture.Run(Front, "Ask", 1));
    CHECK(fixture.Run(Front, "AskChecked", 2));
    fixture.Function("Door.Note").parameters[Scalars] = 2;
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(Front, "checked 0; checked 2"));
    CHECK(fixture.Dropped(VmRpcDrop::SignatureChanged) == 1);

    const uint64 value[] = {3};
    auto refused = fixture.Try(Front, "Ask", value);
    REQUIRE((refused && refused.Value().outcome == VmOutcome::Faulted));
    CHECK(refused.Value().fault.kind == VmFaultKind::ContractViolation);
}

TEST(SparksRpc_WaitingCallsHoldARemovedModule) {
    // 없앤 모듈의 객체로 간 호출은 자리가 왔을 때 버린다. 그때까지 모듈을 붙잡는다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    CHECK(fixture.Run(Front, "Ask", 1));
    CHECK(fixture.session.Detach(fixture.session.Find(Front)));
    const VmLinkedModule* const removing[] = {&fixture.first.main};
    StringBuilder<256> reason(allocator);
    REQUIRE(fixture.session.CheckModuleRemoval(removing, {}, reason));
    REQUIRE(fixture.session.ReserveModuleRemoval(1));
    fixture.session.RemoveModules(removing);
    CHECK(fixture.session.WaitingRpcCount() == 1);
    CHECK(fixture.session.References(fixture.first.main));
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Dropped(VmRpcDrop::ReceiverGone) == 1);
    CHECK(fixture.session.WaitingRpcCount() == 0);
    CHECK(!fixture.session.References(fixture.first.main));
}

TEST(SparksRpc_WaitingCallsFollowReplacedObjects) {
    // 새로 만든 객체로 바뀌면 수신 객체, 루트, 인자가 함께 바뀐다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    static_cast<void>(fixture.Create(Far));
    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    const uint64 peer[] = {Far};
    CHECK(fixture.Run(Front, "AskMany", {}, peer));
    CHECK(fixture.Run(Front, "AskLists", {}, peer));

    // GC가 인자를 본다.
    uint32 seen = 0;
    CHECK(fixture.session.VisitRefValues(
        [](void* context, uint64 value) noexcept {
            *static_cast<uint32*>(context) += value == Far ? 1 : 0;
        },
        &seen));
    CHECK(seen >= 3);

    constexpr uint64 NewFront = 31;
    constexpr uint64 NewRoot = 30;
    constexpr uint64 NewFar = 41;
    CHECK(fixture.session.Detach(fixture.session.Find(Front)));
    static_cast<void>(fixture.Create(NewFront));
    static_cast<void>(fixture.Create(NewFront + 1));
    static_cast<void>(fixture.Create(NewFar));
    const VmObjectRemap remaps[] = {{10, NewRoot}, {Front, NewFront}, {Far, NewFar}};
    VmRemapReport report;
    REQUIRE(fixture.session.RemapObjects(remaps, report));
    CHECK(report.items == 2);
    fixture.host.waiting.Clear();
    REQUIRE(fixture.host.waiting.TryPushBack(NewFront));
    REQUIRE(fixture.host.dead.TryPushBack(Far));
    CHECK(fixture.Run(NewFront + 1, "Ask", 1)); // 옮긴 루트의 뒤에 선다
    CHECK(fixture.session.WaitingRpcCount() == 3);
    fixture.host.waiting.Clear();
    CHECK(fixture.session.RunWaitingRpcs());
    CHECK(fixture.Notes(NewFront, "true first 2 7; 3 a true 0.5; true; 2 false"));
    CHECK(fixture.Notes(NewFront + 1, "note 1"));
}

TEST(SparksRpc_WaitingCallsEndWithTheWorld) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    static_cast<void>(fixture.Create(Front));
    REQUIRE(fixture.host.waiting.TryPushBack(Front));
    const uint64 none[] = {0};
    CHECK(fixture.Run(Front, "AskMany", {}, none));
    CHECK(fixture.session.ReleaseWorldState());
    CHECK(fixture.session.WaitingRpcCount() == 0);
    CHECK(fixture.session.Execution().LiveBuffers() == 0);

    // 닫을 때 남은 것은 Fixture가 본다.
    static_cast<void>(fixture.Create(Far));
    REQUIRE(fixture.host.waiting.TryPushBack(Far));
    CHECK(fixture.Run(Far, "AskMany", {}, none));
    CHECK(fixture.session.WaitingRpcCount() == 1);
}

TEST(SparksRpc_FailedAllocationsLeaveNothingBehind) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 400);
        Fixture fixture(allocator, failing);
        REQUIRE(fixture.Build());
        static_cast<void>(fixture.Create(Front));
        static_cast<void>(fixture.Create(Far));
        REQUIRE(fixture.host.waiting.TryPushBack(Front));
        REQUIRE(fixture.host.waiting.TryPushBack(Far));
        const uint64 none[] = {0};
        const uint64 self[] = {Front};
        failing.FailOnAttempt(attempt);
        bool worked = fixture.Run(Front, "AskMany", {}, none);
        worked = fixture.Run(Front, "AskLists", {}, self) && worked;
        fixture.host.waiting.Clear();
        CHECK(fixture.host.waiting.TryPushBack(Far));
        worked = fixture.Run(Far, "Ask", 1) && worked;
        worked = fixture.session.RunWaitingRpcs().IsOk() && worked;
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!reached) {
            CHECK(worked);
            CHECK(fixture.Notes(Front, "true first 2 7; 3 a true 0.5; false; 2 false"));
            CHECK(fixture.session.WaitingRpcCount() == 1);
            break;
        }

        failures += worked ? 0 : 1;
        // 실패한 뒤에도 남은 것을 돌리거나 버릴 수 있다.
        fixture.host.waiting.Clear();
        CHECK(fixture.session.RunWaitingRpcs());
        CHECK(fixture.session.OpenPhase());
        CHECK(fixture.session.WaitingRpcCount() == 0);
    }

    CHECK(failures > 10);
}

} // namespace sparks_rpc_tests_file
