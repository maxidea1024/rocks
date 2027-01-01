#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 필드의 목록을 복제하지 않고 고치는 규칙의 시험이다(Docs/Design/ScriptRuntime 57장). 소스를
// 컴파일해 session에서 돌리고 복제 횟수·값·알림 수·남은 버퍼를 본다. 시간은 단언하지 않는다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_in_place_tests_file {

namespace {

constexpr StringView Schema = R"({
  "format": 1,
  "package": "Rocks",
  "module": "Engine",
  "types": [
    {
      "name": "Thing",
      "id": "5a7e00000000000000000000000d0001",
      "kind": "object",
      "functions": [
        {
          "name": "Wake",
          "id": "5a7e00000000000000000000000d0002",
          "static": true
        }
      ]
    },
    {
      "name": "Component",
      "id": "5a7e00000000000000000000000d0004",
      "kind": "object"
    },
    {
      "name": "ScriptableComponent",
      "id": "5a7e00000000000000000000000d0003",
      "kind": "object",
      "base": "Component",
      "scriptExtensible": true
    }
  ]
}
)";

constexpr StringView Program = R"(struct Pack {
    var Weight: int = 0;
    var Items: Array<int> = [];
}

struct Node {
    var Value: int = 0;
    var Kids: Array<Node> = [];
    var ByName: Map<string, Node> = [];
}

struct Left {
    var Rights: Array<Right> = [];
}

struct Right {
    var Lefts: Array<Left> = [];
}

class Bag : ScriptableComponent {
    var Flat: Array<int> = [1, 2, 3];
    var Kept: Array<int> = [];
    var Grid: Array<Array<int>> = [[1, 2], [3, 4]];
    var Table: Map<int, int> = [];
    var Named: Map<string, Array<int>> = ["a": [1, 2]];
    var Marks: Set<int> = [];
    var Held: Pack = Pack(Items: [1, 2, 3]);
    var Packs: Array<Pack> = [Pack(Items: [1, 2]), Pack(Items: [3])];
    var Words: Array<string> = ["b", "a"];
    var Total: int = 0;
    var Root: Node = Node(Kids: [Node()]);
    var Deep: Node = Node();
    var Leader: Bag?;

    event Sent(items: Array<int>);

    // ---- 많이 쓰기 ----

    fn AddMany(n: int) {
        Flat.Clear();
        for (i in 0..<n) {
            Flat.Add(i);
        }
    }

    fn SetMany(n: int) {
        for (i in 0..<n) {
            Flat[i % 3] = i;
        }
    }

    fn RemoveMany(n: int) {
        for (i in 0..<n) {
            Flat.Add(i + 10);
            Flat.RemoveAt(3);
        }
    }

    fn InsertMany(n: int) {
        for (i in 0..<n) {
            Flat.Insert(0, i);
            Flat.RemoveAt(0);
        }
    }

    fn TableMany(n: int) {
        for (i in 0..<n) {
            Table[i % 7] = i;
        }
    }

    fn MarksMany(n: int) {
        for (i in 0..<n) {
            _ = Marks.Add(i % 5);
            _ = Marks.Remove(i % 5);
        }
    }

    fn HeldMany(n: int) {
        for (i in 0..<n) {
            Held.Items[i % 3] = i;
            Held.Weight = i;
        }
    }

    fn GridMany(n: int) {
        for (i in 0..<n) {
            Grid[1][i % 2] = i;
        }
    }

    fn NamedMany(n: int) {
        for (i in 0..<n) {
            Named["a"][i % 2] = i;
        }
    }

    fn PacksMany(n: int) {
        for (i in 0..<n) {
            Packs[0].Items[i % 2] = i;
            Packs[0].Weight = i;
        }
    }

    fn LocalMany(n: int) {
        var rows = [[1, 2], [3, 4]];
        for (i in 0..<n) {
            rows[1][i % 2] = i;
        }

        Grid = rows;
    }

    fn CountMany(n: int) {
        for (i in 0..<n) {
            Flat[i % Flat.Count] = i;
        }
    }

    fn TextMany(n: int) {
        for (i in 0..<n) {
            Log.Info("${Flat.Count} ${Flat[0] ?? 0}");
            Flat[0] = i;
        }
    }

    fn SumMany(n: int) {
        for (_ in 0..<n) {
            Flat[0] = (Flat[0] ?? 0) + 1;
        }
    }

    fn PutOne(i: int) {
        Flat[i % 3] = i;
    }

    fn CallMany(n: int) {
        for (i in 0..<n) {
            PutOne(i);
        }
    }

    fn LoopMany(n: int) {
        for (i in 0..<n) {
            for (item in Flat) {
                if (item >= 0) {
                    break;
                }
            }

            Flat[0] = i;
        }
    }

    fn BranchMany(n: int) {
        for (i in 0..<n) {
            let seen = Flat;
            if (i % 2 == 0) {
                Total += seen.Count;
            }

            Flat[0] = i;
        }
    }

    fn Appended(items: Array<int>, value: int): Array<int> {
        var grown = items;
        grown.Add(value);
        return grown;
    }

    // ---- 다른 곳이 함께 쥐었을 때 ----

    fn Alone() {
        Flat[0] = 10;
        Flat[1] = 20;
        Flat[2] = 30;
    }

    fn KeepLocal() {
        Flat[0] = 10;
        let copy = Flat;
        Flat[1] = 20;
        Flat[2] = 30;
        Kept = copy;
    }

    fn EditLocal() {
        Flat[0] = 10;
        var copy = Flat;
        copy[1] = 20;
        copy[2] = 30;
        Kept = copy;
    }

    fn WriteLocalBack() {
        Flat[0] = 10;
        var copy = Flat;
        copy[1] = 20;
        Flat = copy;
    }

    fn MoveOver() {
        Kept.Add(1);
        Flat[0] = 10;
        var copy = Flat;
        copy[1] = 20;
        Kept = copy;
    }

    fn TwoFields() {
        Flat[0] = 10;
        Kept = Flat;
        Flat[1] = 20;
    }

    fn Probe(items: Array<int>): int {
        Flat[1] = 20;
        return items[1] ?? 0;
    }

    fn Argument() {
        Flat[0] = 10;
        Total = Probe(Flat);
    }

    fn Walk() {
        Flat[0] = 10;
        for (item in Flat) {
            Flat[1] = 20;
            Total += item;
        }
    }

    fn CopyStruct() {
        Held.Items[0] = 10;
        let copy = Held;
        Held.Items[1] = 20;
        Kept = copy.Items;
    }

    fn CopyRow() {
        Grid[0][0] = 10;
        let row = Grid[0];
        Grid[0][1] = 20;
        Kept = row ?? [];
    }

    fn CopyGrid() {
        Grid[0][0] = 10;
        let copy = Grid;
        Grid[0][1] = 20;
        Kept = copy[0] ?? [];
    }

    async fn Hold() {
        let copy = Flat;
        await NextTick();
        Kept = copy;
    }

    fn Send() {
        Flat[0] = 10;
        emit Sent(Flat);
        Flat[1] = 20;
    }

    fn Follow(other: Bag) {
        Leader = other;
    }

    on Leader.Sent(items: Array<int>) {
        Kept = items;
    }

    // ---- 자기를 담는 값 ----

    fn OwnKid() {
        var top = Node(Value: 1, Kids: [Node(Value: 2)]);
        top.Kids[0] = top;
        Root = top;
    }

    fn OwnAdd() {
        var top = Node(Value: 1, Kids: [Node(Value: 2), Node(Value: 3)]);
        top.Kids.RemoveAt(1);
        top.Kids.Add(top);
        Root = top;
    }

    fn OwnName() {
        var top = Node(Value: 1, ByName: ["a": Node(Value: 2)]);
        top.ByName["a"] = top;
        Root = top;
    }

    fn FieldOwnKid() {
        Root.Value = 1;
        Root.Kids[0] = Root;
        Root.Kids[0] = Root;
    }

    fn Mutual() {
        var left = Left(Rights: [Right()]);
        var right = Right(Lefts: [Left()]);
        left.Rights[0] = right;
        right.Lefts[0] = left;
        left.Rights[0] = right;
        right.Lefts[0] = left;
        Total = left.Rights.Count + right.Lefts.Count;
    }

    // ---- 깊은 값 ----

    fn DeepenBy(n: int) {
        for (_ in 0..<n) {
            Deep = Node(Kids: [Deep]);
        }
    }

    fn NestFirst() {
        Root.Kids[0].Kids.Add(Deep);
    }

    fn NestWarm() {
        Root.Kids[0].Kids.Add(Node());
        Root.Kids[0].Kids.RemoveAt(0);
        Root.Kids[0].Kids.Add(Deep);
    }

    // ---- fault ----

    fn OutOfRange(at: int) {
        Flat[0] = 10;
        Flat[at] = 20;
        Flat[1] = 30;
    }

    fn RowOutOfRange(at: int) {
        Grid[0][0] = 10;
        Grid[0][at] = 20;
        Grid[0][1] = 30;
    }

    fn RemoveOutOfRange(at: int) {
        Flat[0] = 10;
        Flat.RemoveAt(at);
        Flat[1] = 30;
    }

    fn BadArgument(n: int) {
        Flat[0] = 10;
        Flat[1] = 9223372036854775807 + n;
        Flat[2] = 30;
    }

    fn Steps() {
        Grid[0][0] = 10;
        Grid[0][1] = 20;
        Grid[1].Add(5);
        Grid[1].RemoveAt(0);
        Packs[0].Items[0] = 10;
        Packs[0].Items[1] = 20;
        Named["a"][0] = 10;
        Named["a"][1] = 20;
    }

    fn Fill(n: int) {
        for (i in 0..<n) {
            Flat.Add(i);
        }
    }
}
)";

constexpr StringView Listener = R"(class Bag : ScriptableComponent {
    var Flat: Array<int> = [1, 2, 3];
    var Grid: Array<Array<int>> = [[1, 2], [3, 4]];
    var Held: Array<int> = [];
    var Words: Array<string> = ["a", "b"];
    @net let Items = NetArray<int>();
    @net(MaxCount: 3) let Few = NetArray<int>();
    var FlatChanges: int = 0;
    var GridChanges: int = 0;
    var ItemChanges: int = 0;
    var Added: Array<int> = [];
    var Removed: Array<int> = [];
    var Replaced: Array<int> = [];

    on Flat.Changed() {
        FlatChanges += 1;
    }

    on Grid.Changed() {
        GridChanges += 1;
    }

    on Items.Changed() {
        ItemChanges += 1;
    }

    on Items.ItemAdded(item: int) {
        Added.Add(item);
    }

    on Items.ItemRemoved(item: int) {
        Removed.Add(item);
    }

    on Items.ItemChanged(item: int) {
        Replaced.Add(item);
    }

    on Disable() {
        Flat[0] = 70;
        Flat[1] = 80;
    }

    fn SameFlat() {
        Flat[0] = 1;
        Flat[1] = 2;
        Flat[1] = 2;
    }

    fn ThenSame() {
        Flat[0] = 9;
        Flat[1] = 2;
        Flat[1] = 2;
    }

    fn ThereAndBack() {
        Flat[0] = 9;
        Flat[0] = 1;
    }

    fn ChangeFlat() {
        Flat[0] = 10;
        Flat[1] = 20;
        Flat[2] = 30;
    }

    fn SameGrid() {
        Grid[0][0] = 9;
        Grid[0][0] = 9;
        Grid[1][1] = 4;
    }

    fn ChangeGrid() {
        Grid[0][0] = 9;
        Grid[1][1] = 8;
    }

    fn Order() {
        Flat[0] = 5;
        Flat[0] = 0;
        Flat.Sort();
        Flat.Reverse();
        Flat.Reverse();
    }

    fn SameRows() {
        Grid[1][0] = 1;
        Grid[1][1] = 2;
        Grid.Reverse();
        Grid.Reverse();
    }

    fn SameWords() {
        Words[0] = "c";
        Words[1] = "b";
        Words[0] = "a";
        Words.Sort();
    }

    fn FillItems() {
        Items.Add(1);
        Items.Add(2);
        Items.Add(3);
    }

    fn EditItems() {
        Items[0] = 10;
        Items.RemoveAt(1);
        Items.Add(4);
        Items.RemoveAt(2);
        Items.Add(5);
    }

    fn AddFew(n: int) {
        for (i in 0..<n) {
            Few.Add(i);
        }
    }

    fn Put(value: int) {
        Flat[0] = value;
    }

    fn WakeBetween(other: Bag) {
        other.Put(5);
        other.Put(6);
        Thing.Wake();
        other.Put(7);
        other.Put(8);
    }
}
)";

// 필드 쓰기 알림을 세고, Thing.Wake가 깨울 instance를 켜는 host다.
class CountingHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest&, StringBuilderBase&) noexcept override {
        VmHostBinding binding;
        binding.id = 1;
        return Result<VmHostBinding>::Success(binding);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0 && handle != dead;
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
        auto scope = session->BeginSpawn();
        if (!scope) {
            return VmFaultKind::ContractViolation;
        }

        CHECK(session->JoinSpawn(sleeping));
        auto ran = session->RunLifecycleHook(sleeping, BytecodeHookKind::Enable, true, {});
        CHECK(ran && ran.Value().outcome == VmOutcome::Returned);
        CHECK(session->EndSpawn(scope.Value()));
        return VmFaultKind::None;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    void OnFieldWritten(uint64, const VmLinkedModule& module, uint32,
                        uint32 field) noexcept override {
        const BytecodeModule& code = module.Module();
        if (code.String(code.classFields[field].name) == watched) {
            ++written;
        }
    }

    VmFaultKind OnFieldWriting(uint64) noexcept override {
        if (before != nullptr) {
            before(context);
        }

        return VmFaultKind::None;
    }

    VmSession* session = nullptr;
    uint64 dead = 0;
    uint32 sleeping = NoBytecodeIndex;
    StringView watched;
    uint32 written = 0;
    void (*before)(void* context) noexcept = nullptr;
    void* context = nullptr;
};

// source를 컴파일해 링크한 session이다. Bag instance를 붙이고 메서드를 이름으로 부른다.
class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept : Fixture(allocator, allocator) {
    }

    // values는 session과 실행이 쓰는 allocator다(할당 실패 시험).
    Fixture(Allocator& allocator, Allocator& values) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
          linked(allocator), session(values, &host), reason_(allocator), shown_(allocator) {
        host.session = &session;
    }

    ~Fixture() noexcept {
        session.DetachAll();
        CHECK(session.CloseSession());
        CHECK(session.Execution().LiveBuffers() == 0);
        CHECK(session.Execution().LiveBytes() == 0);
    }

    bool Build(StringView program, bool keepLocals = false) noexcept {
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
        auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", Schema, diagnostics);
        if (!manifest || !source || !schema || !compilation.AddBindingSchema(schema.Value())) {
            return false;
        }

        auto package = compilation.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!module || !compilation.SetKeepLocals(keepLocals) || !compilation.Check(diagnostics) ||
            diagnostics.Count() != 0) {
            SystemAllocator memory;
            StringBuilder<1024> text(memory);
            static_cast<void>(AppendDiagnostics(text, sources, diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        code = compilation.ModuleBytecode(module.Value());
        VmLinkedModule* const links[] = {&linked};
        if (code == nullptr || !LinkModule(*code, &host, linked, reason_) ||
            !LinkImports(links, reason_) || !session.AddModule(linked)) {
            reason_.Append("\n");
            platform::WriteDiagnostic(reason_.View().Data(), reason_.View().ByteCount());
            return false;
        }

        return true;
    }

    uint32 Name(StringView name) const noexcept {
        for (uint32 at = 0; at < code->functions.Size(); ++at) {
            const StringView full = code->String(code->functions[at].name);
            if (full.StartsWith("Bag.") && full.SliceBytes(4, full.ByteCount() - 4) == name) {
                return at;
            }
        }

        CHECK(false);
        return 0;
    }

    // 새 Bag를 handle에 붙인다. 같은 fixture에서 여러 번 만들 수 있다.
    uint32 Create(uint64 handle) noexcept {
        uint32 at = 0;
        while (code->String(code->classes[at].name) != "Bag") {
            ++at;
        }

        VmCallResult init;
        auto made = session.CreateInstance(handle, linked, at, init);
        CHECK(made && init.outcome == VmOutcome::Returned);
        return made ? made.Value() : NoBytecodeIndex;
    }

    void Hook(uint32 instance, BytecodeHookKind kind) noexcept {
        auto ran = session.RunHook(instance, kind, {}, {});
        CHECK(ran && ran.Value().outcome == VmOutcome::Returned);
    }

    // 부르고 결과를 돌려준다. copied는 그 호출이 복제한 컨테이너 수가 된다.
    Result<VmCallResult> Try(uint32 instance, StringView name, Span<const uint64> scalars = {},
                             Span<const uint64> refs = {}) noexcept {
        const uint64 before = session.Execution().CopiedContainers();
        auto called = session.Call(instance, linked, Name(name), scalars, refs, {});
        copied = session.Execution().CopiedContainers() - before;
        return called;
    }

    bool Run(uint32 instance, StringView name, Span<const uint64> scalars = {},
             Span<const uint64> refs = {}) noexcept {
        auto called = Try(instance, name, scalars, refs);
        return called && called.Value().outcome == VmOutcome::Returned && !called.Value().skipped;
    }

    // 필드 값을 안쪽 원소까지 펼친 글자다. 다음 Show까지 유효하다.
    StringView Show(uint64 handle, StringView field) noexcept {
        shown_.Clear();
        SystemAllocator memory;
        Array<VmValueChild> fields(memory);
        CHECK(VmInstanceFields(session, handle, fields));
        for (const VmValueChild& child : fields) {
            if (child.name.View() == field) {
                Append(child.value);
                return shown_.View();
            }
        }

        CHECK(false);
        return shown_.View();
    }

    // 다르면 실제 값을 알린다.
    bool Shows(uint64 handle, StringView field, StringView expected) noexcept {
        if (Show(handle, field) == expected) {
            return true;
        }

        shown_.Append(" is not ").Append(expected).Append("\n");
        platform::WriteDiagnostic(shown_.View().Data(), shown_.View().ByteCount());
        return false;
    }

    const VmBuffer* Buffer(uint64 handle, StringView field) noexcept {
        SystemAllocator memory;
        Array<VmValueChild> fields(memory);
        CHECK(VmInstanceFields(session, handle, fields));
        for (const VmValueChild& child : fields) {
            if (child.name.View() == field) {
                return child.value.Buffer();
            }
        }

        CHECK(false);
        return nullptr;
    }

    CountingHost host;
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    VmLinkedModule linked;
    VmSession session;
    const BytecodeModule* code = nullptr;
    uint64 copied = 0;

private:
    void Append(const VmValueView& value) noexcept {
        const VmBuffer* buffer = value.bank == BytecodeBank::Buf ? value.Buffer() : nullptr;
        if (buffer == nullptr || buffer->kind == VmBufferKind::String) {
            CHECK(VmAppendValue(value, view_, shown_));
            return;
        }

        SystemAllocator memory;
        Array<VmValueChild> children(memory);
        CHECK(VmValueChildren(value, view_, 0, VmValueChildCount(value), children));
        const bool list = VmIsList(buffer->kind) || buffer->kind == VmBufferKind::Set;
        shown_.Append(list ? "[" : "{");
        for (usize at = 0; at < children.Size(); ++at) {
            shown_.Append(at == 0 ? "" : ", ");
            if (!list) {
                shown_.Append(children[at].name.View()).Append(": ");
            }

            Append(children[at].value);
        }

        shown_.Append(list ? "]" : "}");
    }

    StringBuilder<256> reason_;
    StringBuilder<1024> shown_;
    VmValueHost view_;
};

constexpr uint64 First = 11;
constexpr uint64 Second = 12;

} // namespace

TEST(SparksInPlace_ManyWritesCopyOnce) {
    // 첫 쓰기는 조각의 시작 값을 남기므로 복제한다. 경로의 겹마다 한 번이고, 그 뒤에는 복제하지
    // 않는다. Add는 용량을 두 배씩 늘리는 횟수만큼 더한다.
    struct Case {
        StringView method;
        uint64 copies;
        StringView field;
        StringView expected;
    };
    const Case cases[] = {
        {"SetMany", 1, "Flat", "[999, 997, 998]"},
        {"RemoveMany", 2, "Flat", "[1, 2, 3]"},
        {"InsertMany", 2, "Flat", "[1, 2, 3]"},
        {"TableMany", 4, "Table",
         "{[0]: 994, [1]: 995, [2]: 996, [3]: 997, [4]: 998, [5]: 999, [6]: 993}"},
        {"MarksMany", 2, "Marks", "[]"},
        {"HeldMany", 1, "Held", "{Weight: 999, Items: [999, 997, 998]}"},
        {"GridMany", 2, "Grid", "[[1, 2], [998, 999]]"},
        {"NamedMany", 2, "Named", "{[\"a\"]: [998, 999]}"},
        {"PacksMany", 2, "Packs", "[{Weight: 999, Items: [998, 999]}, {Weight: 0, Items: [3]}]"},
        {"LocalMany", 0, "Grid", "[[1, 2], [998, 999]]"},
        {"CountMany", 1, "Flat", "[999, 997, 998]"},
        {"TextMany", 1, "Flat", "[999, 2, 3]"},
        {"SumMany", 1, "Flat", "[1001, 2, 3]"},
        {"CallMany", 1, "Flat", "[999, 997, 998]"},
        {"LoopMany", 1, "Flat", "[999, 2, 3]"},
        {"BranchMany", 1, "Flat", "[999, 2, 3]"},
    };
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    uint64 handle = First;
    for (const Case& entry : cases) {
        const uint32 bag = fixture.Create(handle);
        const uint64 count[] = {1000};
        CHECK(fixture.Run(bag, entry.method, count));
        if (fixture.copied > entry.copies || !fixture.Shows(handle, entry.field, entry.expected)) {
            SystemAllocator memory;
            StringBuilder<128> text(memory);
            text.Append(entry.method).AppendFormat(" copied {}\n", fixture.copied);
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            CHECK(false);
        }

        ++handle;
    }
}

TEST(SparksInPlace_GrowingCopiesOnlyToDoubleTheRoom) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    const uint32 bag = fixture.Create(First);
    const uint64 small[] = {1024};
    CHECK(fixture.Run(bag, "AddMany", small));
    CHECK(fixture.copied <= 12);
    const uint64 large[] = {4096};
    CHECK(fixture.Run(bag, "AddMany", large));
    CHECK(fixture.copied <= 12);
    CHECK(fixture.Buffer(First, "Flat")->count == 4096);
}

TEST(SparksInPlace_SharedValuesStayApart) {
    // 고치는 버퍼를 다른 곳도 쥐었으면 복제한다. 앞의 한 번은 모두 조각의 시작 값 몫이다.
    struct Case {
        StringView method;
        uint64 copies;
        StringView flat;
        StringView kept;
        StringView total;
    };
    const Case cases[] = {
        {"Alone", 1, "[10, 20, 30]", "[]", "0"},
        {"KeepLocal", 2, "[10, 20, 30]", "[10, 2, 3]", "0"},
        {"EditLocal", 2, "[10, 2, 3]", "[10, 20, 30]", "0"},
        {"WriteLocalBack", 1, "[10, 20, 3]", "[]", "0"},
        {"MoveOver", 3, "[10, 2, 3]", "[10, 20, 3]", "0"},
        {"TwoFields", 2, "[10, 20, 3]", "[10, 2, 3]", "0"},
        {"Argument", 2, "[10, 20, 3]", "[]", "2"},
        {"Walk", 2, "[10, 20, 3]", "[]", "15"},
        {"CopyStruct", 2, "[1, 2, 3]", "[10, 2, 3]", "0"},
        {"CopyRow", 3, "[1, 2, 3]", "[10, 2]", "0"},
        {"CopyGrid", 4, "[1, 2, 3]", "[10, 2]", "0"},
        {"Send", 2, "[10, 20, 3]", "[]", "0"},
    };
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    uint64 handle = First;
    for (const Case& entry : cases) {
        const uint32 bag = fixture.Create(handle);
        CHECK(fixture.Run(bag, entry.method));
        const bool same = fixture.copied == entry.copies;
        if (!same || !fixture.Shows(handle, "Flat", entry.flat) ||
            !fixture.Shows(handle, "Kept", entry.kept) ||
            !fixture.Shows(handle, "Total", entry.total)) {
            SystemAllocator memory;
            StringBuilder<128> text(memory);
            text.Append(entry.method).AppendFormat(" copied {}\n", fixture.copied);
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            CHECK(false);
        }

        ++handle;
    }
}

TEST(SparksInPlace_WaitingExecutionKeepsItsValue) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    const uint32 bag = fixture.Create(First);
    fixture.Hook(bag, BytecodeHookKind::Enable);
    auto waiting = fixture.Try(bag, "Hold");
    REQUIRE(waiting && waiting.Value().outcome == VmOutcome::Suspended);
    CHECK(fixture.Run(bag, "Alone"));
    CHECK(fixture.Shows(First, "Kept", "[]"));
    CHECK(fixture.session.Advance(1.0 / 60.0, 1.0 / 60.0));
    CHECK(fixture.Shows(First, "Kept", "[1, 2, 3]"));
    CHECK(fixture.Shows(First, "Flat", "[10, 20, 30]"));
}

TEST(SparksInPlace_SentEventKeepsItsArgument) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    const uint32 sender = fixture.Create(First);
    const uint32 receiver = fixture.Create(Second);
    fixture.Hook(sender, BytecodeHookKind::Enable);
    fixture.Hook(receiver, BytecodeHookKind::Enable);
    const uint64 refs[] = {First};
    CHECK(fixture.Run(receiver, "Follow", {}, refs));
    CHECK(fixture.Run(sender, "Send"));
    CHECK(fixture.Shows(First, "Flat", "[10, 20, 3]"));
    CHECK(fixture.Shows(Second, "Kept", "[10, 2, 3]"));
}

TEST(SparksInPlace_InstancesFromOneDefaultStayApart) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    uint32 at = 0;
    while (fixture.code->String(fixture.code->classes[at].name) != "Bag") {
        ++at;
    }

    // 캡처한 초기값의 버퍼를 두 instance가 함께 쥔다(엔진의 class default와 같다).
    VmInitialValues initial(allocator);
    REQUIRE(fixture.session.CaptureInitialValues(fixture.linked, at, initial));
    auto first = fixture.session.AttachInstance(First, fixture.linked, at, &initial);
    auto second = fixture.session.AttachInstance(Second, fixture.linked, at, &initial);
    REQUIRE(first && second);
    const uint64 few[] = {4};
    const StringView methods[] = {"GridMany", "PacksMany", "HeldMany", "NamedMany"};
    for (const StringView method : methods) {
        CHECK(fixture.Run(first.Value(), method, few));
    }

    CHECK(fixture.Shows(First, "Grid", "[[1, 2], [2, 3]]"));
    CHECK(fixture.Shows(First, "Held", "{Weight: 3, Items: [3, 1, 2]}"));
    CHECK(fixture.Shows(Second, "Grid", "[[1, 2], [3, 4]]"));
    CHECK(fixture.Shows(Second, "Held", "{Weight: 0, Items: [1, 2, 3]}"));
    CHECK(fixture.Shows(Second, "Named", "{[\"a\"]: [1, 2]}"));
    CHECK(fixture.Shows(Second, "Packs", "[{Weight: 0, Items: [1, 2]}, {Weight: 0, Items: [3]}]"));
    fixture.session.ReleaseInitialValues(initial);
}

TEST(SparksInPlace_ValuesNeverHoldThemselves) {
    // 자기를 담는 쓰기를 제자리로 하면 버퍼가 순환해 놓이지 않는다. 남은 버퍼는 Fixture가 본다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    const uint32 bag = fixture.Create(First);
    CHECK(fixture.Run(bag, "OwnKid"));
    CHECK(fixture.Shows(First, "Root",
                        "{Value: 1, Kids: [{Value: 1, Kids: [{Value: 2, Kids: [], ByName: {}}], "
                        "ByName: {}}], ByName: {}}"));
    CHECK(fixture.Run(bag, "OwnAdd"));
    CHECK(fixture.Shows(First, "Root",
                        "{Value: 1, Kids: [{Value: 2, Kids: [], ByName: {}}, {Value: 1, Kids: "
                        "[{Value: 2, Kids: [], ByName: {}}], "
                        "ByName: {}}], ByName: {}}"));
    CHECK(fixture.Run(bag, "OwnName"));
    CHECK(fixture.Shows(First, "Root",
                        "{Value: 1, Kids: [], ByName: {[\"a\"]: {Value: 1, Kids: [], ByName: "
                        "{[\"a\"]: {Value: 2, Kids: [], ByName: {}}}}}}"));
    const uint32 other = fixture.Create(Second);
    CHECK(fixture.Run(other, "FieldOwnKid"));
    CHECK(fixture.Shows(Second, "Root",
                        "{Value: 1, Kids: [{Value: 1, Kids: [{Value: 1, Kids: [{Value: 0, Kids: "
                        "[], ByName: {}}], ByName: {}}], ByName: {}}], ByName: {}}"));
    CHECK(fixture.Run(bag, "Mutual"));
    CHECK(fixture.Shows(First, "Total", "2"));
}

TEST(SparksInPlace_DepthLimitAgreesWithCopying) {
    // 첫 쓰기는 복제하는 길, 앞에 쓰기가 있으면 제자리 길이다. 두 길의 결과가 같아야 하고, 막힌
    // 쓰기는 필드를 바꾸지 않는다.
    SystemAllocator allocator;
    bool refused = false;
    bool allowed = false;
    for (uint64 depth = 24; depth < 36; ++depth) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program));
        VmOutcome outcomes[2] = {};
        uint32 at = 0;
        bool deepened = true;
        const StringView methods[] = {"NestFirst", "NestWarm"};
        for (const StringView method : methods) {
            const uint64 handle = First + at;
            const uint32 bag = fixture.Create(handle);
            const uint64 count[] = {depth};
            deepened = fixture.Run(bag, "DeepenBy", count) && deepened;
            auto called = fixture.Try(bag, method);
            REQUIRE(called);
            outcomes[at++] = called.Value().outcome;
            const VmBuffer* root = fixture.Buffer(handle, "Root");
            if (called.Value().outcome == VmOutcome::Returned) {
                allowed = true;
                CHECK(root->depth <= MaxBufferDepth);
            } else {
                refused = true;
                CHECK(called.Value().fault.kind == VmFaultKind::ContractViolation);
                CHECK(fixture.Shows(handle, "Root",
                                    "{Value: 0, Kids: [{Value: 0, Kids: [], ByName: {}}], "
                                    "ByName: {}}"));
            }
        }

        CHECK(outcomes[0] == outcomes[1]);
        if (!deepened) {
            break;
        }
    }

    CHECK(allowed);
    CHECK(refused);
}

TEST(SparksInPlace_FaultsLeaveTheFieldWhole) {
    struct Case {
        StringView method;
        uint64 argument;
        VmFaultKind fault;
        StringView field;
        StringView expected;
    };
    const Case cases[] = {
        {"OutOfRange", 3, VmFaultKind::IndexOutOfRange, "Flat", "[10, 2, 3]"},
        {"RowOutOfRange", 2, VmFaultKind::IndexOutOfRange, "Grid", "[[10, 2], [3, 4]]"},
        {"RemoveOutOfRange", 3, VmFaultKind::IndexOutOfRange, "Flat", "[10, 2, 3]"},
        {"BadArgument", 1, VmFaultKind::IntegerOverflow, "Flat", "[10, 2, 3]"},
    };
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    uint64 handle = First;
    for (const Case& entry : cases) {
        const uint32 bag = fixture.Create(handle);
        const uint64 argument[] = {entry.argument};
        auto called = fixture.Try(bag, entry.method, argument);
        REQUIRE(called);
        CHECK(called.Value().outcome == VmOutcome::Faulted);
        CHECK(called.Value().fault.kind == entry.fault);
        CHECK(fixture.Shows(handle, entry.field, entry.expected));
        // 다음 실행은 앞 실행이 적어 둔 것을 쓰지 않는다.
        const uint32 next = fixture.Create(handle + 100);
        CHECK(fixture.Run(next, "Alone"));
        CHECK(fixture.Shows(handle + 100, "Flat", "[10, 20, 30]"));
        ++handle;
    }
}

namespace {

// Steps의 문장이 하나씩 끝난 뒤의 값이다.
constexpr StringView GridStates[] = {"[[1, 2], [3, 4]]", "[[10, 2], [3, 4]]", "[[10, 20], [3, 4]]",
                                     "[[10, 20], [3, 4, 5]]", "[[10, 20], [4, 5]]"};
constexpr StringView PackStates[] = {"[{Weight: 0, Items: [1, 2]}, {Weight: 0, Items: [3]}]",
                                     "[{Weight: 0, Items: [10, 2]}, {Weight: 0, Items: [3]}]",
                                     "[{Weight: 0, Items: [10, 20]}, {Weight: 0, Items: [3]}]"};
constexpr StringView NameStates[] = {"{[\"a\"]: [1, 2]}", "{[\"a\"]: [10, 2]}",
                                     "{[\"a\"]: [10, 20]}"};

// 세 필드가 저마다 states 가운데 하나이고, 앞 필드가 끝나기 전에 뒤 필드가 바뀌지 않았는지다. 끝난
// 문장 수를 돌려준다(어긋나면 -1).
int32 FinishedSteps(Fixture& fixture, uint64 handle) noexcept {
    int32 finished = 0;
    bool open = false;
    const auto take = [&](StringView field, Span<const StringView> states) noexcept {
        const StringView shown = fixture.Show(handle, field);
        for (usize at = 0; at < states.Size(); ++at) {
            if (shown == states[at]) {
                if (open && at != 0) {
                    return false;
                }

                finished += static_cast<int32>(at);
                open = open || at + 1 != states.Size();
                return true;
            }
        }

        return false;
    };
    return take("Grid", GridStates) && take("Packs", PackStates) && take("Named", NameStates)
               ? finished
               : -1;
}

} // namespace

TEST(SparksInPlace_BudgetEndsBetweenStatements) {
    // 명령 예산을 하나씩 늘린다. 어느 자리에서 끝나도 필드는 문장 사이의 값이다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    uint32 seen = 0;
    uint64 budget = 1;
    for (uint64 handle = First;; ++handle, ++budget) {
        REQUIRE(budget < 1000);
        VmSessionBudgets budgets;
        CHECK(fixture.session.SetBudgets(budgets));
        const uint32 bag = fixture.Create(handle);
        budgets.fragmentInstructions = budget;
        CHECK(fixture.session.SetBudgets(budgets));
        auto called = fixture.Try(bag, "Steps");
        REQUIRE(called);
        const int32 finished = FinishedSteps(fixture, handle);
        REQUIRE(finished >= 0);
        seen |= uint32(1) << finished;
        if (called.Value().outcome == VmOutcome::Returned) {
            CHECK(finished == 8);
            break;
        }

        CHECK(called.Value().fault.kind == VmFaultKind::BudgetExceeded);
        CHECK(fixture.session.Detach(bag));
    }

    CHECK(seen == 0x1FF);
}

TEST(SparksInPlace_FailedAllocationsLeaveTheFieldWhole) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Fixture fixture(allocator, failing);
    REQUIRE(fixture.Build(Program));
    uint32 failures = 0;
    uint64 handle = First;
    for (uint64 attempt = 1;; ++attempt, ++handle) {
        REQUIRE(attempt < 200);
        const uint32 bag = fixture.Create(handle);
        failing.FailOnAttempt(attempt);
        auto called = fixture.Try(bag, "Steps");
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const int32 finished = FinishedSteps(fixture, handle);
        REQUIRE(finished >= 0);
        CHECK(fixture.session.Detach(bag));
        if (!reached) {
            REQUIRE(called && called.Value().outcome == VmOutcome::Returned);
            CHECK(finished == 8);
            break;
        }

        failures += called ? 0 : 1;
    }

    CHECK(failures > 3);
}

TEST(SparksInPlace_InstanceMemoryRefusesTheWrite) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    const uint32 bag = fixture.Create(First);
    VmSessionBudgets budgets;
    budgets.instanceMemory = 4096;
    CHECK(fixture.session.SetBudgets(budgets));
    const uint64 count[] = {1000};
    auto called = fixture.Try(bag, "Fill", count);
    REQUIRE(called);
    CHECK(called.Value().outcome == VmOutcome::Faulted);
    CHECK(called.Value().fault.kind == VmFaultKind::BudgetExceeded);
    // 끝까지 채운 원소만 남는다: 1, 2, 3 뒤로 0부터 차례다.
    const VmBuffer* flat = fixture.Buffer(First, "Flat");
    const uint64* values = reinterpret_cast<const uint64*>(flat->Bytes());
    CHECK(flat->count > 100);
    CHECK(flat->count < 1000);
    // 거절한 원소는 들어가지 않았다: 지금 목록은 예산 안이다. Flat은 첫 Buf 필드다.
    CHECK(fixture.session.InstanceBufferFits(bag, 0, flat));
    for (uint32 at = 3; at < flat->count; ++at) {
        CHECK(values[at] == at - 3);
    }
}

TEST(SparksInPlace_ElementLimitRefusesTheWrite) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    const uint32 bag = fixture.Create(First);
    const uint64 three[] = {3};
    CHECK(fixture.Run(bag, "AddFew", three));
    CHECK(fixture.Shows(First, "Few", "[0, 1, 2]"));
    const uint32 other = fixture.Create(Second);
    const uint64 four[] = {4};
    auto called = fixture.Try(other, "AddFew", four);
    REQUIRE(called);
    CHECK(called.Value().outcome == VmOutcome::Faulted);
    CHECK(called.Value().fault.elementLimit == 3);
    CHECK(fixture.Shows(Second, "Few", "[0, 1, 2]"));
}

TEST(SparksInPlace_NotifiesOnlyRealChanges) {
    struct Case {
        StringView method;
        StringView field;
        uint32 written;
        StringView expected;
    };
    const Case cases[] = {
        {"SameFlat", "Flat", 0, "[1, 2, 3]"},
        {"ThenSame", "Flat", 1, "[9, 2, 3]"},
        {"ThereAndBack", "Flat", 2, "[1, 2, 3]"},
        {"ChangeFlat", "Flat", 3, "[10, 20, 30]"},
        {"SameGrid", "Grid", 1, "[[9, 2], [3, 4]]"},
        {"ChangeGrid", "Grid", 2, "[[9, 2], [3, 8]]"},
        // 0, 2, 3은 이미 순서대로라 Sort는 바꾸지 않는다.
        {"Order", "Flat", 4, "[0, 2, 3]"},
        {"SameWords", "Words", 2, "[\"a\", \"b\"]"},
        // 뒤집을 때는 두 줄의 값이 같다. 버퍼가 달라도 바뀐 것이 아니다.
        {"SameRows", "Grid", 2, "[[1, 2], [1, 2]]"},
    };
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    uint64 handle = First;
    for (const Case& entry : cases) {
        const uint32 bag = fixture.Create(handle);
        fixture.host.watched = entry.field;
        fixture.host.written = 0;
        CHECK(fixture.Run(bag, entry.method));
        if (fixture.host.written != entry.written ||
            !fixture.Shows(handle, entry.field, entry.expected)) {
            SystemAllocator memory;
            StringBuilder<128> text(memory);
            text.Append(entry.method).AppendFormat(" notified {}\n", fixture.host.written);
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            CHECK(false);
        }

        ++handle;
    }
}

TEST(SparksInPlace_ChangedComparesWithTheStart) {
    struct Case {
        StringView method;
        StringView counter;
        StringView changes;
    };
    const Case cases[] = {
        {"SameFlat", "FlatChanges", "0"},   {"ThereAndBack", "FlatChanges", "0"},
        {"ChangeFlat", "FlatChanges", "1"}, {"ThenSame", "FlatChanges", "1"},
        {"SameGrid", "GridChanges", "1"},   {"ChangeGrid", "GridChanges", "1"},
    };
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    uint64 handle = First;
    for (const Case& entry : cases) {
        const uint32 bag = fixture.Create(handle);
        fixture.Hook(bag, BytecodeHookKind::Enable);
        CHECK(fixture.Run(bag, entry.method));
        CHECK(fixture.Shows(handle, entry.counter, entry.changes));
        ++handle;
    }

    // 끄는 동안의 쓰기는 값만 바꾼다.
    const uint32 bag = fixture.Create(handle);
    fixture.Hook(bag, BytecodeHookKind::Enable);
    fixture.Hook(bag, BytecodeHookKind::Disable);
    CHECK(fixture.Shows(handle, "Flat", "[70, 80, 3]"));
    CHECK(fixture.Shows(handle, "FlatChanges", "0"));
}

TEST(SparksInPlace_ElementEventsAndIdsFollowTheEdits) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    const uint32 bag = fixture.Create(First);
    fixture.Hook(bag, BytecodeHookKind::Enable);
    CHECK(fixture.Run(bag, "FillItems"));
    CHECK(fixture.Shows(First, "Added", "[1, 2, 3]"));
    CHECK(fixture.Shows(First, "ItemChanges", "1"));
    CHECK(fixture.Run(bag, "EditItems"));
    CHECK(fixture.Shows(First, "Items", "[10, 3, 5]"));
    CHECK(fixture.Shows(First, "ItemChanges", "2"));
    CHECK(fixture.Shows(First, "Added", "[1, 2, 3, 5]"));
    CHECK(fixture.Shows(First, "Removed", "[2]"));
    CHECK(fixture.Shows(First, "Replaced", "[10]"));
    // 지운 원소의 ID는 다시 쓰지 않는다: 4는 넣었다 지운 원소의 것이다.
    const VmBuffer* items = fixture.Buffer(First, "Items");
    const uint64* slots = reinterpret_cast<const uint64*>(items->Bytes());
    CHECK(slots[0] == 1);
    CHECK(slots[2] == 3);
    CHECK(slots[4] == 5);
    CHECK(items->nextElementId == 6);
}

TEST(SparksInPlace_EnableInsideTheRunStartsANewRecord) {
    // 켜지기 전의 쓰기는 Changed를 내지 않는다. 같은 조각에서 켜진 뒤의 첫 쓰기는 그때 값을 새 시작
    // 값으로 남기므로 다시 복제한다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    const uint32 driver = fixture.Create(First);
    fixture.Hook(driver, BytecodeHookKind::Enable);
    fixture.host.sleeping = fixture.Create(Second);
    const uint64 refs[] = {Second};
    CHECK(fixture.Run(driver, "WakeBetween", {}, refs));
    CHECK(fixture.copied == 2);
    CHECK(fixture.Shows(Second, "Flat", "[8, 2, 3]"));
    CHECK(fixture.Shows(Second, "FlatChanges", "1"));
}

TEST(SparksInPlace_EditWorldSeesTheOldValueFirst) {
    // 편집 World의 host는 값을 바꾸기 직전에 되돌리기 값을 뜬다. 그때 필드는 고치기 전 값이다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Listener));
    const uint32 bag = fixture.Create(First);
    struct Seen {
        Fixture* fixture;
        StringBuilder<256> values;
    } seen{&fixture, StringBuilder<256>(allocator)};
    fixture.host.context = &seen;
    fixture.host.before = [](void* context) noexcept {
        Seen& at = *static_cast<Seen*>(context);
        at.values.Append(at.fixture->Show(First, "Flat")).Append(" ");
    };
    fixture.host.SetWatchesFieldWrites(true);
    CHECK(fixture.Run(bag, "ChangeFlat"));
    CHECK(fixture.copied == 3);
    CHECK(seen.values.View() == "[1, 2, 3] [10, 2, 3] [10, 20, 3] ");
    CHECK(fixture.Shows(First, "Flat", "[10, 20, 30]"));
}

namespace {

constexpr StringView Stepped = R"(class Bag : ScriptableComponent {
    var Flat: Array<int> = [1, 2, 3];
    var Total: int = 0;

    fn Edit() {
        Flat[0] = 10;
        var copy = Flat;
        copy[1] = 20;
        Flat = copy;
        Total = copy.Count;
        Total = 9;
    }

    fn Read() {
        let seen = Flat;
        Total = seen.Count;
        Total = 5;
        Total = 6;
    }

    fn Branch() {
        let seen = Flat;
        if (Total == 0) {
            Total = 5;
            Total = 6;
        } else {
            Total = seen.Count;
        }

        Total = 7;
    }
}
)";

// 문장마다 멈춰 필드와 지역 변수를 적는다.
class Stepper final : public VmDebugClient {
public:
    Stepper(Allocator& allocator, Fixture& fixture, StringView local) noexcept
        : log(allocator), fixture_(fixture), local_(local) {
    }

    VmStopAction OnStopped(VmDebugger& debugger, const VmStop&) noexcept override {
        SystemAllocator memory;
        Array<VmDebugLocal> locals(memory);
        CHECK(debugger.Locals(0, 0, locals));
        log.Append(fixture_.Show(First, "Flat"));
        for (const VmDebugLocal& local : locals) {
            VmValueView value;
            if (local.name != local_) {
                continue;
            }

            if (!local.available || !VmViewLocal(*fixture_.code, local, value)) {
                log.Append(" gone");
                continue;
            }

            Array<VmValueChild> children(memory);
            VmValueHost host;
            CHECK(VmValueChildren(value, host, 0, 8, children));
            if (children.IsEmpty()) {
                log.Append(" empty");
            }

            for (const VmValueChild& child : children) {
                log.Append(" ");
                CHECK(VmAppendValue(child.value, host, log));
            }
        }

        log.Append("; ");
        return VmStopAction::StepOver;
    }

    void OnModuleUnavailable(const VmLinkedModule&, ErrorCode) noexcept override {
        CHECK(false);
    }

    StringBuilder<1024> log;

private:
    Fixture& fixture_;
    StringView local_;
};

} // namespace

TEST(SparksInPlace_DebuggerShowsEachStatement) {
    // copy[1] = 20과 Flat = copy 사이에서 멈출 수 있으면 Flat은 앞 값이어야 한다. 지역 변수는 다 쓴
    // 뒤에도 이름이 보이는 범위 끝까지 값을 보인다.
    struct Case {
        StringView method;
        StringView local;
        bool keepLocals;
        StringView expected;
    };
    const Case cases[] = {
        {"Edit", "copy", true,
         "[1, 2, 3]; [10, 2, 3]; [10, 2, 3] 10 2 3; [10, 2, 3] 10 20 3; [10, 20, 3] 10 20 3; "
         "[10, 20, 3] 10 20 3; [10, 20, 3] 10 20 3; "},
        {"Read", "seen", true,
         "[1, 2, 3]; [1, 2, 3] 1 2 3; [1, 2, 3] 1 2 3; [1, 2, 3] 1 2 3; [1, 2, 3] 1 2 3; "},
        // 지역 변수를 남기지 않는 빌드는 다 쓴 값을 비운다. 비운 뒤에는 빈 목록이 아니라 값이
        // 없다고 보인다. 값을 쓰지 않는 갈래도 같다.
        {"Read", "seen", false, "[1, 2, 3]; [1, 2, 3] 1 2 3; [1, 2, 3]; [1, 2, 3]; [1, 2, 3]; "},
        {"Branch", "seen", false,
         "[1, 2, 3]; [1, 2, 3] 1 2 3; [1, 2, 3]; [1, 2, 3]; [1, 2, 3]; [1, 2, 3]; "},
    };
    SystemAllocator allocator;
    for (const Case& entry : cases) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Stepped, entry.keepLocals));
        const uint32 bag = fixture.Create(First);
        Stepper stepper(allocator, fixture, entry.local);
        VmDebugger debugger(allocator, stepper);
        REQUIRE(debugger.Attach(fixture.session));
        debugger.RequestPause();
        CHECK(fixture.Run(bag, entry.method));
        if (stepper.log.View() != entry.expected) {
            stepper.log.Append("\n");
            platform::WriteDiagnostic(stepper.log.View().Data(), stepper.log.View().ByteCount());
            CHECK(false);
        }

        CHECK(debugger.Detach());
    }
}

} // namespace sparks_in_place_tests_file
