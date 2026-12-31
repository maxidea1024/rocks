#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/NetContainers.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "NamedProgramTestSupport.h"

// Sparks 표준 복제 컨테이너의 실행부 시험이다(Docs/Design/ScriptRuntime/56-EI7b.ko.md EI7b2c): 엔진
// 필드 등록, 엔진 쪽 쓰기가 물려받는 원소 ID와 그 이벤트, 원소 수 상한의 보고, reload가 지키는 ID,
// 같은 연산을 한 C++ 컨테이너와의 대조를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_net_container_tests_file {

namespace {

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [] }
] })";

constexpr StringView Names[] = {"Point",     "Point.X",    "Bag",       "Bag.Items",
                                "Bag.Names", "Bag.Scores", "Bag.Marks", "Bag.Few",
                                "Bag.Spots", "Bag.Trace",  "Point.Y"};
constexpr usize FirstNames = 10; // Point.Y는 reload한 프로그램에만 있다

constexpr StringView Program = R"(struct Point {
    var X: int = 0;
}

class Bag : Actor {
    @net let Items = NetArray<int>();
    @net(MaxElementBytes: 16) let Names = NetList<string>();
    @net let Scores = NetMap<int, int>();
    @net let Marks = NetSet<int>();
    @net(MaxCount: 2) let Few = NetArray<int>();
    @net let Spots = NetArray<Point>();
    var Trace: string = "";

    fn Fill() {
        Items.Add(10);
        Items.Add(20);
        Items.Add(30);
        Names.Add("a");
        Names.Add("b");
        Scores[1] = 5;
        if (Marks.Add(7)) {
            Trace = "";
        }
        Spots.Add(Point(X: 1));
        Spots.Add(Point(X: 2));
    }

    fn Edit() {
        Items.RemoveAt(0);
        Names.Insert(0, "z");
        Scores[1] = 6;
        Scores[2] = 9;
        if (Marks.Add(8)) {
            Trace = "";
        }
        Spots[0].X = 9;
    }

    fn Forget() { Trace = ""; }
    fn AddFew(value: int) { Few.Add(value); }

    on Items.ItemRemoved(item: int) { Trace = "${Trace}-${item} "; }
    on Items.ItemAdded(item: int) { Trace = "${Trace}+${item} "; }
    on Items.ItemChanged(item: int) { Trace = "${Trace}=${item} "; }
    on Spots.ItemChanged(item: Point) { Trace = "${Trace}*${item.X} "; }
}
)";

struct Entry {
    uint32 id = 0;
    int64 value = 0;
};

struct Named {
    uint32 id = 0;
    StringView value;
};

// 타입 등록과 컴파일한 프로그램이다(Bench보다 오래 산다).
struct Stage {
    explicit Stage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), compiled(allocator) {
        ready =
            static_cast<bool>(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~Stage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    TypeRegistry types;
    ModuleRegistration registration;
    Compiled compiled;
    bool ready = false;
};

struct Bench {
    Bench(Allocator& allocator, Stage& stage) noexcept
        : memory(allocator), types(stage.types), registry(allocator, stage.types, {0x4e43, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    bool Start(const sparks::BytecodeModule* module, const NamedProgram& program) noexcept {
        if (module == nullptr) {
            return false;
        }

        auto added = runtime.AddModule(*module, reason);
        if (!added || !runtime.RegisterClasses(*added.Value(), reason)) {
            return FailWith("register", reason.View());
        }

        linked = added.Value();
        names = program;
        bagType = program.ClassId("Bag");
        auto made = registry.NewObject<MathTarget>(access, bagType, {}, {});
        if (!made) {
            return FailWith("spawn", ErrorCodeName(made.Error()));
        }

        bag = made.Value().Handle();
        return Lifecycle(ExternalLifecycleHook::Awake) && Lifecycle(ExternalLifecycleHook::Enable);
    }

    bool Lifecycle(ExternalLifecycleHook hook) noexcept {
        auto lease = types.Acquire(bagType);
        if (!lease) {
            return FailWith("lease", ErrorCodeName(lease.Error()));
        }

        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = true;
        call.fresh = hook == ExternalLifecycleHook::Awake;
        auto ran = ops.lifecycle(ops, bag, call);
        return (ran && ran.Value() == ExternalLifecycleOutcome::Done) ||
               FailWith("lifecycle", "not done");
    }

    // 바뀐 프로그램으로 reload하고 새 revision이 된 클래스 수를 준다(실패면 ~0).
    uint32 Reload(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const modules[] = {module};
        reason.Clear();
        auto report = runtime.ReloadModules(modules, sparks::VmReloadExecutions::Cancel, reason);
        if (!report) {
            static_cast<void>(FailWith("reload", reason.View()));
            return ~uint32{0};
        }

        linked = runtime.Session().Modules()[0];
        return report.Value().typeRevisions;
    }

    uint32 Instance() noexcept {
        return runtime.Session().Find(runtime.Host().ToVm(bag).Value());
    }

    sparks::VmCallResult Call(StringView function,
                              std::initializer_list<uint64> scalars = {}) noexcept {
        auto called =
            runtime.Session().Call(Instance(), *linked, FunctionNamed(linked->Module(), function),
                                   Span<const uint64>(scalars.begin(), scalars.size()),
                                   Span<const uint64>(), Span<sparks::VmBuffer* const>());
        if (!called) {
            static_cast<void>(FailWith("call", function));
            return {};
        }

        return called.Value();
    }

    bool Runs(StringView function, std::initializer_list<uint64> scalars = {}) noexcept {
        return Call(function, scalars).outcome == sparks::VmOutcome::Returned ||
               FailWith("run", function);
    }

    // Bag의 필드 name이 지금 쥔 버퍼다.
    const sparks::VmBuffer* Buffer(StringView name) noexcept {
        const sparks::BytecodeModule& module = linked->Module();
        const uint32 classIndex = ClassNamed(module, "Bag");
        const sparks::BytecodeClass& entry = module.classes[classIndex];
        for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
            sparks::VmFieldLocation location;
            if (module.String(module.classFields[at].name) == name &&
                runtime.Session().FieldLocation(*linked, classIndex, at, location)) {
                return runtime.Session().InstanceStorage(Instance()).buffers[location.at];
            }
        }

        static_cast<void>(FailWith("field", name));
        return nullptr;
    }

    // 목록이 이 ID와 값이고 다음 번호가 next인지다.
    bool Holds(StringView name, uint32 next, std::initializer_list<Entry> expected) noexcept {
        const sparks::VmBuffer* const buffer = Buffer(name);
        if (buffer == nullptr || buffer->kind != sparks::VmBufferKind::NetArray ||
            buffer->nextElementId != next || buffer->count != expected.size()) {
            return ShowList(name);
        }

        uint32 at = 0;
        for (const Entry& entry : expected) {
            const uint64* const element = sparks::VmContainerElement(buffer, at++);
            if (element[0] != entry.id || static_cast<int64>(element[1]) != entry.value) {
                return ShowList(name);
            }
        }

        return true;
    }

    bool HoldsNames(uint32 next, std::initializer_list<Named> expected) noexcept {
        const sparks::VmBuffer* const buffer = Buffer("Names");
        if (buffer == nullptr || buffer->nextElementId != next ||
            buffer->count != expected.size()) {
            return ShowList("Names");
        }

        uint32 at = 0;
        for (const Named& entry : expected) {
            const uint64* const element = sparks::VmContainerElement(buffer, at++);
            const auto* const text =
                reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(element[1]));
            if (element[0] != entry.id || sparks::VmStringOf(text) != entry.value) {
                return ShowList("Names");
            }
        }

        return true;
    }

    // Spots의 ID와 X다.
    bool HoldsSpots(uint32 next, std::initializer_list<Entry> expected) noexcept {
        const sparks::VmBuffer* const buffer = Buffer("Spots");
        if (buffer == nullptr || buffer->nextElementId != next ||
            buffer->count != expected.size()) {
            return ShowList("Spots");
        }

        uint32 at = 0;
        for (const Entry& entry : expected) {
            const uint64* const element = sparks::VmContainerElement(buffer, at++);
            const PathStep steps[] = {{names.IdOf("Bag.Spots"), at - 1, PathSelector::Index},
                                      {names.IdOf("Point.X")}};
            FieldValue x(memory);
            if (element[0] != entry.id || !PathRead(registry, access, bag, {steps}, x) ||
                x.signedInteger != entry.value) {
                return ShowList("Spots");
            }
        }

        return true;
    }

    bool ShowList(StringView name) noexcept {
        StringBuilder<1024> text(memory);
        text.Append(name);
        if (const sparks::VmBuffer* const buffer = Buffer(name); buffer != nullptr) {
            text.AppendFormat(" kind {} next {}:", static_cast<uint32>(buffer->kind),
                              buffer->nextElementId);
            for (uint32 at = 0; at < buffer->count && buffer->keySlots != 0; ++at) {
                const uint64* const element = sparks::VmContainerElement(buffer, at);
                text.AppendFormat(" {}={}", element[0], element[1]);
            }
        }

        return FailWith("list", text.View());
    }

    bool Traced(StringView expected) noexcept {
        const StringView trace = sparks::VmStringOf(Buffer("Trace"));
        return trace == expected || FailWith("trace", trace);
    }

    // 엔진 쪽에서 Items[index]를 쓴다. ReadOnly 필드라 복원 쓰기를 쓴다.
    bool WriteItem(uint32 index, int64 value) noexcept {
        const PathStep step{names.IdOf("Bag.Items"), index, PathSelector::Index};
        FieldValue written(memory);
        written.kind = ValueKind::Int64;
        written.signedInteger = value;
        return static_cast<bool>(PathRestoreValue(
            registry, access, bag, PropertyPath{Span<const PathStep>(&step, 1)}, written));
    }

    Allocator& memory;
    TypeRegistry& types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    NamedProgram names;
    TypeId bagType{};
    ObjectHandle bag{};
    const sparks::VmLinkedModule* linked = nullptr;
};

constexpr NamedProgram BagProgram{Program, Span<const StringView>(Names, FirstNames)};

const sparks::BytecodeModule* Compile(Allocator& allocator, Stage& stage, Compiled& compiled,
                                      const NamedProgram& program) noexcept {
    return CompileProgram(stage.types, allocator, compiled, program, SchemaText, {});
}

// text의 from을 to로 한 번 바꾼다.
bool Replaced(StringBuilderBase& out, StringView text, StringView from, StringView to) noexcept {
    const usize at = text.Find(from, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return FailWith("replace", from);
    }

    const usize after = at + from.ByteCount();
    out.Append(text.SliceBytes(0, at)).Append(to);
    out.Append(text.SliceBytes(after, text.ByteCount() - after));
    return !out.HasFailed();
}

class SparksLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "Sparks") {
            limited = limited ||
                      event.message.Contains("'Bag.Few' holds at most 2 elements (its MaxCount)",
                                             StringComparison::CaseSensitive);
        }

        return Result<void>::Success();
    }

    bool limited = false;
};

} // namespace

// 엔진은 네 타입을 읽기 전용 Array·Map·Set으로 읽고, 복제 테이블만 종류를 안다(7b-D29).
TEST(ScriptNetContainers_RegisterAsReadOnlyContainers) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
    struct Expected {
        StringView name;
        ValueKind kind;
        sparks::BytecodeNetContainer container;
        uint32 maxCount;
    };
    using Net = sparks::BytecodeNetContainer;
    constexpr Expected Fields[] = {{"Bag.Items", ValueKind::Array, Net::Array, 0},
                                   {"Bag.Names", ValueKind::Array, Net::List, 0},
                                   {"Bag.Scores", ValueKind::Map, Net::Map, 0},
                                   {"Bag.Marks", ValueKind::Set, Net::Set, 0},
                                   {"Bag.Few", ValueKind::Array, Net::Array, 2},
                                   {"Bag.Spots", ValueKind::Array, Net::Array, 0}};
    auto lease = stage.types.Acquire(bench.bagType);
    REQUIRE(lease);
    const Span<const ScriptNetField> net = bench.runtime.NetFields(bench.bagType);
    REQUIRE(net.Size() == sizeof(Fields) / sizeof(Fields[0]));
    for (usize at = 0; at < net.Size(); ++at) {
        const Expected& expected = Fields[at];
        const Guid id = BagProgram.IdOf(expected.name);
        CHECK(net[at].field == id);
        CHECK(net[at].container == expected.container);
        CHECK(net[at].net.maxCount == expected.maxCount);
        bool found = false;
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (field.id == id) {
                found = true;
                CHECK(field.value.kind == expected.kind);
                CHECK((field.flags & static_cast<uint32>(FieldFlags::ReadOnly)) != 0);
                CHECK((field.flags & static_cast<uint32>(FieldFlags::ScriptReadOnly)) != 0);
            }
        }

        CHECK(found);
    }

    // 원소 읽기는 ID를 건너뛴다. 보통 쓰기는 ReadOnly라 거부한다.
    REQUIRE(bench.Runs("Bag.Fill"));
    const PathStep step{BagProgram.IdOf("Bag.Items"), 1, PathSelector::Index};
    const PropertyPath path{Span<const PathStep>(&step, 1)};
    FieldValue item(allocator);
    REQUIRE(PathRead(bench.registry, bench.access, bench.bag, path, item));
    CHECK(item.signedInteger == 20);
    CHECK(!PathWrite(bench.registry, bench.access, bench.bag, path, item));
    CHECK(bench.Holds("Items", 4, {{1, 10}, {2, 20}, {3, 30}}));
    CHECK(bench.HoldsSpots(3, {{1, 1}, {2, 2}}));
}

// 필드를 통째로 쓰면(편집 되돌리기) 자리가 같은 원소는 ID를 지키고 늘어난 원소는 새 ID를 받는다.
// 다음 번호는 줄지 않는다. 이벤트는 ID로 가른다(7b-D13).
TEST(ScriptNetContainers_EngineWritesKeepElementIds) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
    REQUIRE(bench.Runs("Bag.Fill"));
    const Guid fields[] = {BagProgram.IdOf("Bag.Items"), BagProgram.IdOf("Bag.Names"),
                           BagProgram.IdOf("Bag.Scores"), BagProgram.IdOf("Bag.Marks"),
                           BagProgram.IdOf("Bag.Spots")};
    constexpr usize Count = sizeof(fields) / sizeof(fields[0]);
    Allocator& objects = bench.registry.ObjectAllocator();
    DetachedValue items(objects);
    DetachedValue texts(objects);
    DetachedValue scores(objects);
    DetachedValue marks(objects);
    DetachedValue spots(objects);
    DetachedValue* const values[] = {&items, &texts, &scores, &marks, &spots};
    for (usize at = 0; at < Count; ++at) {
        REQUIRE(CaptureUndoValue(bench.registry, bench.access, bench.bag, fields[at], *values[at]));
    }

    REQUIRE(bench.Runs("Bag.Edit"));
    CHECK(bench.Holds("Items", 4, {{3, 30}, {2, 20}}));
    CHECK(bench.HoldsNames(6, {{3, "z"}, {4, "a"}, {5, "b"}}));
    CHECK(bench.HoldsSpots(3, {{1, 9}, {2, 2}}));
    REQUIRE(bench.Runs("Bag.Forget"));

    UndoTarget target;
    target.object = bench.bag;
    target.fields = fields;
    target.values = values;
    auto undone = ApplyUndo(bench.registry, bench.access, Span<const UndoTarget>(&target, 1));
    REQUIRE(undone);
    CHECK(undone.Value().failed == 0);
    CHECK(bench.Holds("Items", 5, {{3, 10}, {2, 20}, {4, 30}}));
    CHECK(bench.HoldsNames(6, {{3, "a"}, {4, "b"}}));
    CHECK(bench.HoldsSpots(3, {{1, 1}, {2, 2}}));
    CHECK(bench.Buffer("Scores")->count == 1);
    CHECK(bench.Buffer("Marks")->count == 1);
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("+30 =10 *1 "));

    // 다시 하기도 같은 규칙이다. 지운 ID 4를 다시 쓰지 않는다.
    REQUIRE(bench.Runs("Bag.Forget"));
    auto redone = ApplyUndo(bench.registry, bench.access, Span<const UndoTarget>(&target, 1));
    REQUIRE(redone);
    CHECK(redone.Value().failed == 0);
    CHECK(bench.Holds("Items", 5, {{3, 30}, {2, 20}}));
    CHECK(bench.HoldsNames(7, {{3, "z"}, {4, "a"}, {6, "b"}}));
    CHECK(bench.HoldsSpots(3, {{1, 9}, {2, 2}}));
    CHECK(bench.Buffer("Scores")->count == 2);
    CHECK(bench.Buffer("Marks")->count == 2);
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("-30 =30 *9 "));
}

// 마지막 번호를 쓰면 1부터 새로 매긴 번호가 필드에 남는다(7b-D13). 다음에 더할 때 또 매기지 않는다.
TEST(ScriptNetContainers_FieldKeepsTheRestartedIds) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
    REQUIRE(bench.Runs("Bag.AddFew", {1}));
    const_cast<sparks::VmBuffer*>(bench.Buffer("Few"))->nextElementId = sparks::VmLastElementId;
    REQUIRE(bench.Runs("Bag.AddFew", {2}));
    CHECK(bench.Holds("Few", 3, {{1, 1}, {2, 2}}));
    REQUIRE(bench.Runs("Bag.Fill"));
    const_cast<sparks::VmBuffer*>(bench.Buffer("Items"))->nextElementId = sparks::VmLastElementId;
    REQUIRE(bench.Runs("Bag.Edit"));
    CHECK(bench.Holds("Items", sparks::VmLastElementId, {{3, 30}, {2, 20}}));
    REQUIRE(bench.Runs("Bag.Fill"));
    CHECK(bench.Holds("Items", 6, {{1, 30}, {2, 20}, {3, 10}, {4, 20}, {5, 30}}));
}

// 판정은 다음 전달 때다. 두 번의 쓰기 사이에 전달이 없으면 하나로 합쳐진다(7b-D26 — NW15가 객체
// 하나의 적용 한 번마다 전달해야 하는 까닭이다).
TEST(ScriptNetContainers_EachDeliveryJudgesOnce) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
    REQUIRE(bench.Runs("Bag.Fill"));
    REQUIRE(bench.Runs("Bag.Forget"));
    REQUIRE(bench.WriteItem(1, 21));
    REQUIRE(bench.WriteItem(1, 20));
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced(""));

    REQUIRE(bench.WriteItem(1, 21));
    REQUIRE(bench.runtime.OpenStage());
    REQUIRE(bench.WriteItem(1, 20));
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("=21 =20 "));
    CHECK(bench.Holds("Items", 4, {{1, 10}, {2, 20}, {3, 30}}));
}

// `MaxCount:`를 넘긴 추가는 fault이고 필드는 그대로다. 보고에 필드와 상한이 있다(7b-D31).
TEST(ScriptNetContainers_ReportTheElementLimit) {
    SystemAllocator allocator;
    SparksLogCapture capture;
    ManualScriptLogs logs;
    REQUIRE(logs.logs.AddSink(capture));
    {
        LogInstallScope installed(logs.logs);
        Stage stage(allocator);
        REQUIRE(stage.ready);
        Bench bench(allocator, stage);
        REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
        REQUIRE(bench.Runs("Bag.AddFew", {1}));
        REQUIRE(bench.Runs("Bag.AddFew", {2}));
        logs.Pump();
        CHECK(!capture.limited);
        const sparks::VmCallResult over = bench.Call("Bag.AddFew", {3});
        CHECK(over.outcome == sparks::VmOutcome::Faulted);
        CHECK(over.fault.kind == sparks::VmFaultKind::BudgetExceeded);
        CHECK(over.fault.elementLimit == 2);
        REQUIRE(over.fault.limitedField != sparks::NoBytecodeIndex);
        CHECK(bench.Holds("Few", 3, {{1, 1}, {2, 2}}));
        logs.Pump();
        CHECK(capture.limited);
    }
}

// reload는 원소 ID와 다음 번호를 지킨다. 원소 struct의 필드가 늘어도 같다. 엔진 값 형식이 같은
// `NetArray`와 `NetList`를 바꿔도 새 revision이다(7b-D30).
TEST(ScriptNetContainers_ReloadKeepsElementIds) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Compiled wider(allocator);
    Compiled listed(allocator);
    StringBuilder<4096> widerText(allocator);
    StringBuilder<4096> listedText(allocator);
    REQUIRE(Replaced(widerText, Program, "    var X: int = 0;\n",
                     "    var X: int = 0;\n    var Y: int = 5;\n"));
    REQUIRE(Replaced(listedText, widerText.View(), "let Items = NetArray<int>()",
                     "let Items = NetList<int>()"));
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, BagProgram), BagProgram));
    REQUIRE(bench.Runs("Bag.Fill"));
    REQUIRE(bench.Runs("Bag.Edit"));

    const NamedProgram wide{widerText.View(), Span<const StringView>(Names)};
    const sparks::BytecodeModule* const second = Compile(allocator, stage, wider, wide);
    REQUIRE(second != nullptr);
    REQUIRE(bench.Reload(second) != ~uint32{0});
    CHECK(bench.Holds("Items", 4, {{3, 30}, {2, 20}}));
    CHECK(bench.HoldsNames(6, {{3, "z"}, {4, "a"}, {5, "b"}}));
    CHECK(bench.HoldsSpots(3, {{1, 9}, {2, 2}}));

    const NamedProgram list{listedText.View(), Span<const StringView>(Names)};
    const sparks::BytecodeModule* const third = Compile(allocator, stage, listed, list);
    REQUIRE(third != nullptr);
    CHECK(bench.Reload(third) == 1);
    const Span<const ScriptNetField> net = bench.runtime.NetFields(bench.bagType);
    REQUIRE(net.Size() == 6);
    CHECK(net[0].container == sparks::BytecodeNetContainer::List);
}

// 한 단계의 전달 상한에 걸려 다음 단계로 넘어간 원소 이벤트다. 그사이 꺼졌다 켜진 instance는 받지
// 않고(7b-D33) reload가 끼면 `Reset`으로 바뀐다(7b-D30). 한 조각의 이벤트는 4,096개까지
// 낸다(7b-D24).
TEST(ScriptNetContainers_CarriedAndLimitedEvents) {
    constexpr StringView Flood = R"(class Bag : Actor {
    @net(MaxCount: 5000) let Items = NetArray<int>();
    var Trace: string = "";
    var Added = 0;

    fn Fill(count: int, last: int) {
        Items.Clear();
        for (_ in 1..<count) {
            Items.Add(1);
        }

        Items.Add(last);
    }

    fn Forget() { Trace = ""; Added = 0; }

    on Enable() { Trace = "${Trace}count ${Items.Count} "; }
    on Items.ItemAdded(item: int) {
        Added += 1;
        if (item != 1) {
            Trace = "${Trace}+${item} ";
        }
    }
    on Items.Reset() { Trace = "${Trace}reset ${Items.Count} "; }
}
)";
    static constexpr StringView FloodNames[] = {"Bag", "Bag.Items", "Bag.Trace", "Bag.Added",
                                                "Bag.Extra"};
    constexpr NamedProgram FloodProgram{Flood, Span<const StringView>(FloodNames, 4)};
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Compiled changed(allocator);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, FloodProgram), FloodProgram));
    const auto added = [&]() noexcept {
        const PathStep step{FloodProgram.IdOf("Bag.Added")};
        FieldValue value(allocator);
        return PathRead(bench.registry, bench.access, bench.bag,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   ? value.signedInteger
                   : -1;
    };
    // 새 단계에서 이벤트를 상한 가까이 내고, 마지막 원소가 value인 조각을 하나 더해 그 이벤트가
    // 다음 단계로 넘어가게 한다.
    const auto carry = [&](uint64 value) noexcept {
        // 전달은 조각마다 원소 512개와 `Changed`의 자리 하나다.
        constexpr uint32 Fills = sparks::VmSession::MaxDeliveriesPerPhase / 512;
        bool good = bench.Runs("Bag.Forget") && bench.runtime.OpenStage();
        for (uint32 at = 0; at + 1 < Fills && good; ++at) {
            good = bench.Runs("Bag.Fill", {512, 1});
        }

        return good && bench.Runs("Bag.Fill", {512, value}) && bench.Traced("") &&
               added() < int64{sparks::VmSession::MaxDeliveriesPerPhase};
    };
    REQUIRE(bench.runtime.OpenStage());
    REQUIRE(bench.Runs("Bag.Forget"));
    REQUIRE(bench.Runs("Bag.Fill", {4096, 1}));
    CHECK(added() == 4096);
    CHECK(bench.Traced(""));
    CHECK(bench.runtime.Session().DroppedElementEvents() == 0);
    REQUIRE(bench.Runs("Bag.Fill", {4097, 1}));
    CHECK(added() == 4096);
    CHECK(bench.Traced("reset 4097 "));
    CHECK(bench.runtime.Session().DroppedElementEvents() == 1);

    // 이월된 이벤트는 다음 단계에 온다.
    REQUIRE(carry(5));
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("+5 "));
    CHECK(added() == int64{sparks::VmSession::MaxDeliveriesPerPhase});

    // 그사이 껐다 켜면 `on Enable`이 새 값을 읽었으므로 오지 않는다.
    REQUIRE(carry(6));
    REQUIRE(bench.Lifecycle(ExternalLifecycleHook::Disable));
    REQUIRE(bench.Lifecycle(ExternalLifecycleHook::Enable));
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("count 512 "));

    // 그사이 reload하면 옛 모양의 원소 대신 다시 읽으라고 알린다.
    StringBuilder<4096> text(allocator);
    REQUIRE(
        Replaced(text, Flood, "    var Added = 0;\n", "    var Added = 0;\n    var Extra = 0;\n"));
    const NamedProgram extended{text.View(), Span<const StringView>(FloodNames)};
    const sparks::BytecodeModule* const second = Compile(allocator, stage, changed, extended);
    REQUIRE(second != nullptr);
    REQUIRE(carry(7));
    REQUIRE(bench.Reload(second) != ~uint32{0});
    CHECK(bench.Traced(""));
    REQUIRE(bench.runtime.OpenStage());
    CHECK(bench.Traced("reset 512 "));
}

// 같은 연산을 한 C++ `NetArray`·`NetList`와 원소 ID가 늘 같다. 받는 쪽은 C++ 규칙으로 놓는다.
TEST(ScriptNetContainers_IdsMatchTheEngineContainers) {
    constexpr StringView Mirror = R"(class Bag : Actor {
    @net let Items = NetArray<int>();
    @net let Rows = NetList<int>();

    fn Add(value: int) { Items.Add(value); Rows.Add(value); }
    fn Put(at: int, value: int) { Items[at] = value; Rows[at] = value; }
    fn Drop(at: int) { Items.RemoveAt(at); Rows.RemoveAt(at); }
    fn Insert(at: int, value: int) { Items.Add(value); Rows.Insert(at, value); }
    fn Wipe() { Items.Clear(); Rows.Clear(); }
}
)";
    static constexpr StringView MirrorNames[] = {"Bag", "Bag.Items", "Bag.Rows"};
    constexpr NamedProgram MirrorProgram{Mirror, Span<const StringView>(MirrorNames)};
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(Compile(allocator, stage, stage.compiled, MirrorProgram), MirrorProgram));
    NetArray<int64> items(allocator);
    NetList<int64> rows(allocator);
    const auto same = [&](StringView name, const auto& expected) noexcept {
        const sparks::VmBuffer* const buffer = bench.Buffer(name);
        if ((buffer == nullptr ? 0 : buffer->count) != expected.Size()) {
            return bench.ShowList(name);
        }

        for (uint32 at = 0; at < expected.Size(); ++at) {
            const uint64* const element = sparks::VmContainerElement(buffer, at);
            if (element[0] != expected.IdAt(at) || static_cast<int64>(element[1]) != expected[at]) {
                return bench.ShowList(name);
            }
        }

        return true;
    };
    RandomStream random(56);
    for (uint32 step = 0; step < 400; ++step) {
        const uint32 size = static_cast<uint32>(items.Size());
        const uint32 choice = random.NextUInt32Below(size == 0 ? 4 : 20);
        const uint32 at = size == 0 ? 0 : random.NextUInt32Below(size);
        const int64 value = static_cast<int64>(random.NextUInt32Below(1000));
        const uint64 word = static_cast<uint64>(value);
        if (choice < 6) {
            REQUIRE(bench.Runs("Bag.Add", {word}));
            REQUIRE(items.TryPushBack(value) && rows.TryPushBack(value));
        } else if (choice < 9) {
            REQUIRE(bench.Runs("Bag.Insert", {at, word}));
            REQUIRE(items.TryPushBack(value) && rows.TryInsert(value, at));
        } else if (choice < 13) {
            REQUIRE(bench.Runs("Bag.Put", {at, word}));
            REQUIRE(items.TrySet(at, value) && rows.TrySet(at, value));
        } else if (choice < 19) {
            REQUIRE(bench.Runs("Bag.Drop", {at}));
            REQUIRE(items.TryRemoveAt(at) && rows.TryRemoveAt(at));
        } else {
            REQUIRE(bench.Runs("Bag.Wipe"));
            items.Clear();
            rows.Clear();
        }

        REQUIRE(same("Items", items));
        REQUIRE(same("Rows", rows));
    }
}

} // namespace script_net_container_tests_file
