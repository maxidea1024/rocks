#include "StateTreePropertyRefTestSupport.h"

#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <StateTreeTestFixtures/TestOtherValue.generated.h>
#include <StateTreeTestFixtures/TestOtherValue.h>

// property ref 실행 시험이다(Docs/Design/StateTree 8.7·8.8절, SR2c3): 자리마다 읽기·쓰기, 고르는
// 중인 상태의 임시 매개변수, 없는 자리, 실행 밖, 할당 실패.
namespace rocks::test {

namespace state_tree_property_ref_exec_tests_file {

namespace {

using namespace state_tree_property_ref_test;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestOtherValue;
using Status = StateTreeRunStatus;

constexpr int32 GlobalValue = 5;
constexpr int32 WrittenValue = 41;
constexpr usize ArrayCount = 3;
constexpr usize LineCount = 2;
// 실패할 할당 순번을 늘려 가는 상한이다(배열 하나와 줄마다 문자열 하나 — 넉넉하다).
constexpr uint64 MaxFailureAttempts = 16;
constexpr StringView LongText =
    "a text that is longer than any inline string buffer in the engine, so writing it allocates";

// 결과가 code로 실패했는지다.
bool FailsWith(const Result<void>& result, ErrorCode code) noexcept {
    return !result && result.Error() == code;
}

// 전역 매개변수의 멤버 번호다(BagField).
enum GlobalMember : usize {
    CountMember,
    FlagMember,
    ModeMember,
    TextMember,
    InnerMember,
    OwnerMember,
    SoftMember,
    CountsMember,
    ModesMember,
    LabelsMember,
    LinesMember
};

// 멤버마다 ref 하나로 묶은 task T와, 같은 상태에서 뒤에 전역 Value를 복사로 받는 probe U다.
struct GlobalsTree {
    explicit GlobalsTree(PropertyRefCallback& callback) noexcept : exec(1) {
        using Type = PropertyBagPropertyType;
        using Container = PropertyBagContainerType;
        const TypeId enumType = GeneratedType<TestContextEnum>::Id();
        const TypeId structType = GeneratedType<TestContextValue>::Id();
        const TypeId objectType = GeneratedType<TestContextObject>::Id();
        const BagMember members[] = {
            {"Value", Type::Int32},
            {"Flag", Type::Bool},
            {"Mode", Type::Enum, enumType},
            {"Text", Type::String},
            {"Inner", Type::Struct, structType},
            {"Owner", Type::Object, objectType},
            {"Soft", Type::SoftObject, objectType},
            {"Counts", Type::Int32, TypeId{}, Container::Array},
            {"Modes", Type::Enum, enumType, Container::Array},
            {"Labels", Type::Struct, structType, Container::Array},
            {"Lines", Type::Struct, GeneratedType<PropertyRefLine>::Id(), Container::Array}};
        StateTree* tree = exec.Get<StateTree>(exec.tree);
        if (tree == nullptr || !MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator,
                                        members, tree->parameters)) {
            return;
        }

        tree->parametersId = exec.scene.NextId();
        const ObjectHandle root = exec.Root("Root");
        task = AddRefTask(exec, root, "T", target, &callback);
        const ObjectHandle probe = exec.Task(root, "U");
        ready = exec.scene.registered && task != Guid{} &&
                tree->parameters.SetInt64(ValueName, GlobalValue).IsOk() &&
                Refer(CountMember, "count") && Refer(FlagMember, "flag") &&
                Refer(ModeMember, "mode") && Refer(TextMember, "text") &&
                Refer(InnerMember, "inner") && Refer(OwnerMember, "owner") &&
                Refer(SoftMember, "softOwner") && Refer(CountsMember, "counts") &&
                Refer(ModesMember, "modes") && Refer(LabelsMember, "labels") &&
                Refer(LinesMember, "lines") &&
                FeedNode(exec, tree->parametersId, IdOf<ProbeTask>(exec, probe));
    }

    bool Refer(GlobalMember member, StringView name) noexcept {
        const StateTreeBindingSegment from[] = {state_tree_binding_test::Segment(BagField(member))};
        const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(exec, name)};
        return BindPath(exec, exec.Get<StateTree>(exec.tree)->parametersId, Segments(from), task,
                        Segments(to));
    }

    ExecScene exec;
    PropertyRefData target;
    Guid task;
    bool ready = false;
};

// LongText 하나씩인 줄 LineCount개를 넣는다.
bool FillLines(Array<PropertyRefLine>& lines, Allocator& allocator) noexcept {
    for (usize index = 0; index < LineCount; ++index) {
        PropertyRefLine line(allocator);
        if (!line.text.TryAssign(LongText) || !lines.TryPushBack(Move(line))) {
            return false;
        }
    }

    return true;
}

bool HasLines(const Array<PropertyRefLine>& lines) noexcept {
    for (const PropertyRefLine& line : lines) {
        if (line.text.View() != LongText) {
            return false;
        }
    }

    return lines.Size() == LineCount;
}

// value를 쓰고 다시 읽은 값이 같은지다(== 비교).
template <class T>
bool WritesAndReads(const StateTreePropertyRef& reference, StateTreeExecutionContext& context,
                    const T& value) noexcept {
    T read{};
    return reference.TryWrite(context, value) && reference.TryRead(context, read) && read == value;
}

} // namespace

// 매개변수 묶음의 종류마다 쓰고 읽는다. 쓴 값은 묶음에 바로 있고 같은 상태의 뒤 노드가 복사로
// 받는다. 칸에 든 값과 형식 지움 배열은 주소가 없다.
TEST(StateTreePropertyRef_ExecParameters) {
    const Guid softAsset{0x5352326333000000ull, 7};
    uint32 calls = 0;
    ObjectHandle owner;
    Allocator* allocator = nullptr;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        int32 count = 0;
        CHECK(refs.count.TryRead(context, count) && count == GlobalValue);
        CHECK(WritesAndReads(refs.count, context, WrittenValue));
        CHECK(WritesAndReads(refs.flag, context, true));
        CHECK(WritesAndReads(refs.mode, context, TestContextEnum::Second));
        WeakObjectRef<TestContextObject> readOwner;
        CHECK(refs.owner.TryWrite(context, WeakObjectRef<TestContextObject>(owner)));
        CHECK(refs.owner.TryRead(context, readOwner) && readOwner.Handle() == owner);
        CHECK(refs.count.GetMutablePtr<int32>(context) == nullptr);
        CHECK(refs.flag.GetMutablePtr<bool>(context) == nullptr);
        CHECK(refs.mode.GetMutablePtr<TestContextEnum>(context) == nullptr);

        String text(*allocator);
        REQUIRE(text.TryAssign(LongText));
        CHECK(refs.text.TryWrite(context, text));
        String* const stored = refs.text.GetMutablePtr<String>(context);
        REQUIRE(stored != nullptr);
        CHECK(stored->View() == LongText);
        // 자기 자신을 써도 값이 남는다.
        CHECK(refs.text.TryWrite(context, *stored));
        String readText(*allocator);
        CHECK(refs.text.TryRead(context, readText) && readText.View() == LongText);

        TestContextValue inner;
        inner.value = WrittenValue;
        CHECK(refs.inner.TryWrite(context, inner));
        TestContextValue* const storedInner = refs.inner.GetMutablePtr<TestContextValue>(context);
        REQUIRE(storedInner != nullptr);
        CHECK(storedInner->value == WrittenValue);
        ++storedInner->value;
        CHECK(refs.inner.TryRead(context, inner) && inner.value == WrittenValue + 1);

        SoftObjectRef<TestContextObject> soft(*allocator);
        soft.asset = AssetId{softAsset};
        REQUIRE(soft.objectPath.TryAssign("Outer.Inner"));
        CHECK(refs.softOwner.TryWrite(context, soft));
        SoftObjectRef<TestContextObject> readSoft(*allocator);
        CHECK(refs.softOwner.TryRead(context, readSoft));
        CHECK(readSoft.asset == soft.asset && readSoft.objectPath.View() == "Outer.Inner");

        Array<int32> counts(*allocator);
        Array<TestContextEnum> modes(*allocator);
        Array<TestContextValue> labels(*allocator);
        for (usize index = 0; index < ArrayCount; ++index) {
            TestContextValue label;
            label.value = static_cast<int32>(index) + 1;
            REQUIRE(counts.TryPushBack(label.value));
            REQUIRE(
                modes.TryPushBack(index == 1 ? TestContextEnum::Second : TestContextEnum::First));
            REQUIRE(labels.TryPushBack(label));
        }

        CHECK(refs.counts.TryWrite(context, counts));
        CHECK(refs.modes.TryWrite(context, modes));
        CHECK(refs.labels.TryWrite(context, labels));
        Array<int32>* const storedCounts = refs.counts.GetMutablePtr<Array<int32>>(context);
        REQUIRE(storedCounts != nullptr);
        CHECK(storedCounts->Size() == ArrayCount && (*storedCounts)[2] == 3);
        CHECK(refs.counts.TryWrite(context, *storedCounts));
        Array<int32> readCounts(*allocator);
        REQUIRE(refs.counts.TryRead(context, readCounts));
        CHECK(readCounts.Size() == ArrayCount && readCounts[0] == 1 && readCounts[2] == 3);
        CHECK(refs.modes.GetMutablePtr<Array<TestContextEnum>>(context) == nullptr);
        CHECK(refs.labels.GetMutablePtr<Array<TestContextValue>>(context) == nullptr);
        Array<TestContextEnum> readModes(*allocator);
        Array<TestContextValue> readLabels(*allocator);
        REQUIRE(refs.modes.TryRead(context, readModes));
        REQUIRE(refs.labels.TryRead(context, readLabels));
        REQUIRE(readModes.Size() == ArrayCount && readLabels.Size() == ArrayCount);
        CHECK(readModes[0] == TestContextEnum::First && readModes[1] == TestContextEnum::Second);
        CHECK(readLabels[0].value == 1 && readLabels[2].value == 3);

        // 읽는 배열의 길이는 늘거나 준다.
        Array<PropertyRefLine> lines(*allocator);
        REQUIRE(FillLines(lines, *allocator));
        CHECK(refs.lines.TryWrite(context, lines));
        Array<PropertyRefLine> readLines(*allocator);
        CHECK(refs.lines.TryRead(context, readLines) && HasLines(readLines));
        REQUIRE(readLines.TryPushBack(PropertyRefLine(*allocator)));
        CHECK(refs.lines.TryRead(context, readLines) && HasLines(readLines));
    });
    GlobalsTree tree(onTask);
    REQUIRE(tree.ready);
    owner = tree.exec.tree;
    allocator = &tree.exec.scene.env.allocator;
    ExecRun run(tree.exec.Build(), *allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(calls == 1);
    // T가 쓴 값을 뒤 task U의 입력 복사가 읽는다.
    CHECK(tree.exec.log.Find("U", TestCall::EnterState).value == WrittenValue);
    const PropertyBag& globals = run.data.GlobalParameters();
    CHECK(ValueOf(globals) == WrittenValue);
    CHECK(globals.GetBool("Flag").Value());
    CHECK(globals.GetEnum("Mode", GeneratedType<TestContextEnum>::Id()).Value() ==
          static_cast<int64>(TestContextEnum::Second));
    CHECK(globals.GetString("Text").Value() == LongText);
    CHECK(globals.GetArray("Modes").Value().Num() == ArrayCount);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 노드 출력 멤버를 가리킨다: 값 주소, bit는 이웃 bit를 건드리지 않고 주소가 없다, 배열 원소는
// 범위를 실행 중에 본다. 이어진 ref는 같은 자리를 본다.
TEST(StateTreePropertyRef_ExecOutputs) {
    uint32 calls = 0;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        int32* const result = refs.count.GetMutablePtr<int32>(context);
        REQUIRE(result != nullptr);
        *result = WrittenValue;
        CHECK(WritesAndReads(refs.flag, context, true));
        CHECK(refs.flag.GetMutablePtr<bool>(context) == nullptr);

        // counts[1]은 배열이 비어 있는 동안 자리가 없다.
        int32 element = 0;
        CHECK(FailsWith(refs.number.TryRead(context, element), ErrorCode::NotFound));
        CHECK(refs.number.GetMutablePtr<int32>(context) == nullptr);
        Array<int32>* const counts = refs.counts.GetMutablePtr<Array<int32>>(context);
        REQUIRE(counts != nullptr);
        REQUIRE(counts->TryPushBack(1) && counts->TryPushBack(2));
        CHECK(refs.number.TryRead(context, element) && element == 2);
        CHECK(refs.number.TryWrite(context, WrittenValue));
        CHECK((*counts)[0] == 1 && (*counts)[1] == WrittenValue);
    });
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    PropertyRefSourceData source(exec.scene.env.allocator);
    const PropertyRefData target;
    const ObjectHandle root = exec.Root("Root");
    const Guid from = AddRefTask(exec, root, "S", source);
    const Guid middle = AddRefTask(exec, root, "M", source);
    const Guid to = AddRefTask(exec, root, "T", target, &onTask);
    REQUIRE(from != Guid{} && middle != Guid{} && to != Guid{});
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(exec, "result")};
    const StateTreeBindingSegment chain[] = {FieldSegment<PropertyRefSourceData>(exec, "chain")};
    const StateTreeBindingSegment ready[] = {FieldSegment<PropertyRefSourceData>(exec, "ready")};
    const StateTreeBindingSegment counts[] = {FieldSegment<PropertyRefSourceData>(exec, "counts")};
    const StateTreeBindingSegment second[] = {
        FieldSegment<PropertyRefSourceData>(exec, "counts", 1)};
    const StateTreeBindingSegment toCount[] = {FieldSegment<PropertyRefData>(exec, "count")};
    const StateTreeBindingSegment toFlag[] = {FieldSegment<PropertyRefData>(exec, "flag")};
    const StateTreeBindingSegment toCounts[] = {FieldSegment<PropertyRefData>(exec, "counts")};
    const StateTreeBindingSegment toNumber[] = {FieldSegment<PropertyRefData>(exec, "number")};
    REQUIRE(BindPath(exec, from, Segments(result), middle, Segments(chain)));
    REQUIRE(BindPath(exec, middle, Segments(chain), to, Segments(toCount)));
    REQUIRE(BindPath(exec, from, Segments(ready), to, Segments(toFlag)));
    REQUIRE(BindPath(exec, from, Segments(counts), to, Segments(toCounts)));
    REQUIRE(BindPath(exec, from, Segments(second), to, Segments(toNumber)));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(calls == 1);
    const PropertyRefSourceData* const written = InstanceOf<PropertyRefSourceData>(run, from);
    REQUIRE(written != nullptr);
    CHECK(written->result == WrittenValue);
    CHECK(written->ready == 1 && written->done == 0);
    CHECK(InstanceOf<PropertyRefSourceData>(run, middle)->result == 0);

    // 다시 시작해도 번호는 template의 것이라 새 자리를 가리킨다.
    REQUIRE(run.context.Stop() == Status::Stopped);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(calls == 2);
    CHECK(InstanceOf<PropertyRefSourceData>(run, from)->result == WrittenValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// InstancedStruct 안을 가리키는 ref는 담긴 형식이 컴파일 때와 같을 때만 자리가 있다.
TEST(StateTreePropertyRef_ExecInstanced) {
    uint32 ticks = 0;
    bool missing = false;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        const PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        int32 value = 0;
        if (call == TestCall::EnterState) {
            CHECK(refs.count.TryRead(context, value) && value == GlobalValue);
            CHECK(refs.count.TryWrite(context, WrittenValue));
        } else if (call == TestCall::Tick) {
            ++ticks;
            missing = FailsWith(refs.count.TryRead(context, value), ErrorCode::NotFound) &&
                      FailsWith(refs.count.TryWrite(context, value), ErrorCode::NotFound) &&
                      refs.count.GetMutablePtr<int32>(context) == nullptr;
        }
    });
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    Allocator& allocator = exec.scene.env.allocator;
    TypeRegistry& types = exec.scene.registry.Types();
    PropertyRefNestedData source(allocator);
    REQUIRE(source.box.Emplace<TestContextValue>(types, allocator));
    source.box.Get<TestContextValue>()->value = GlobalValue;
    const PropertyRefData target;
    const ObjectHandle root = exec.Root("Root");
    const Guid from = AddRefTask(exec, root, "S", source);
    const Guid to = AddRefTask(exec, root, "T", target, &onTask);
    REQUIRE(from != Guid{} && to != Guid{});
    const StateTreeBindingSegment boxed[] = {FieldSegment<PropertyRefNestedData>(exec, "box"),
                                             FieldSegment<TestContextValue>(exec, "value")};
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefData>(exec, "count")};
    REQUIRE(BindPath(exec, from, Segments(boxed), to, Segments(count)));
    ExecRun run(exec.Build(), allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    InstancedStruct<>& box = InstanceOf<PropertyRefNestedData>(run, from)->box;
    REQUIRE(box.Get<TestContextValue>() != nullptr);
    CHECK(box.Get<TestContextValue>()->value == WrittenValue);
    REQUIRE(box.Emplace<TestOtherValue>(types, allocator));
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(ticks == 1 && missing);
    CHECK(box.Get<TestOtherValue>()->other == 0);
    missing = false;
    box.Reset();
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(ticks == 2 && missing);
    CHECK(run.context.Stop() == Status::Stopped);
}

// enter condition의 ref는 고르는 중인 상태의 임시 매개변수를 읽고 쓴다. 들어간 상태의 task가 그
// 값을 본다. 함께 들어가는 조상의 task는 아직 자리가 없다.
TEST(StateTreePropertyRef_ExecSelection) {
    int32 tested = 0;
    int32 entered = 0;
    bool missing = false;
    CallbackOf onCondition([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                               TestCall) noexcept {
        PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        CHECK(refs.count.TryRead(context, tested));
        CHECK(refs.count.TryWrite(context, WrittenValue));
        int32 value = 0;
        missing = FailsWith(refs.number.TryRead(context, value), ErrorCode::NotFound);
    });
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            CHECK(context.InstanceDataAs<PropertyRefData>(node)->count.TryRead(context, entered));
        }
    });
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    PropertyRefSourceData source(exec.scene.env.allocator);
    const PropertyRefData target;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const Guid globals = AddGlobals(exec, GlobalValue);
    const Guid parameters = AddParameters(exec, a, 0);
    const Guid rootTask = AddRefTask(exec, root, "RT", source);
    const Guid condition = AddRefCondition(exec, a, "AC", target, &onCondition);
    const Guid task = AddRefTask(exec, a, "AT", target, &onTask);
    REQUIRE(FeedParameters(exec, globals, parameters));
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(exec, "result")};
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefData>(exec, "count")};
    const StateTreeBindingSegment number[] = {FieldSegment<PropertyRefData>(exec, "number")};
    REQUIRE(BindPath(exec, parameters, Segments(bag), condition, Segments(count)));
    REQUIRE(BindPath(exec, rootTask, Segments(result), condition, Segments(number)));
    REQUIRE(BindPath(exec, parameters, Segments(bag), task, Segments(count)));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(tested == GlobalValue);
    CHECK(missing);
    CHECK(entered == WrittenValue);
    CHECK(ActiveValue(run, "A") == WrittenValue);
    CHECK(ValueOf(run.data.GlobalParameters()) == GlobalValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 오류 코드: 묶이지 않음·콜백 밖·다른 문맥은 NotReady, 형식이 다르면 TypeMismatch. 값은 그대로다.
TEST(StateTreePropertyRef_ExecErrors) {
    uint32 calls = 0;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        int32 value = -1;
        CHECK(!refs.number.IsBound() && refs.number.optional);
        CHECK(FailsWith(refs.number.TryRead(context, value), ErrorCode::NotReady));
        CHECK(FailsWith(refs.number.TryWrite(context, value), ErrorCode::NotReady));
        CHECK(refs.number.GetMutablePtr<int32>(context) == nullptr);
        float real = -1.0f;
        CHECK(FailsWith(refs.count.TryRead(context, real), ErrorCode::TypeMismatch));
        CHECK(FailsWith(refs.count.TryWrite(context, int64{1}), ErrorCode::TypeMismatch));
        CHECK(refs.inner.GetMutablePtr<int32>(context) == nullptr);
        StateTreeExecutionContext fresh(context.InstanceData());
        CHECK(FailsWith(refs.count.TryRead(fresh, value), ErrorCode::NotReady));
        CHECK(value == -1 && real == -1.0f);
    });
    GlobalsTree tree(onTask);
    REQUIRE(tree.ready);
    ExecRun run(tree.exec.Build(), tree.exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(calls == 1);
    const StateTreePropertyRef outside = InstanceOf<PropertyRefData>(run, tree.task)->count;
    REQUIRE(outside.IsBound());
    int32 value = -1;
    CHECK(FailsWith(outside.TryRead(run.context, value), ErrorCode::NotReady));
    CHECK(FailsWith(outside.TryWrite(run.context, value), ErrorCode::NotReady));
    CHECK(value == -1 && ValueOf(run.data.GlobalParameters()) == GlobalValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 쓰기의 할당 실패는 OutOfMemory이고 값은 그대로다. tree는 계속 돈다(처리는 노드 몫이다).
TEST(StateTreePropertyRef_ExecWriteFailure) {
    state_tree_test::TreeLiveAllocator* live = nullptr;
    Allocator* allocator = nullptr;
    uint32 calls = 0;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        String text(*allocator);
        REQUIRE(text.TryAssign(LongText));
        live->FailOnce(1);
        CHECK(FailsWith(refs.text.TryWrite(context, text), ErrorCode::OutOfMemory));
        CHECK(live->attempts == 1);
        CHECK(refs.text.GetMutablePtr<String>(context)->IsEmpty());
        live->FailFrom(0);
        CHECK(refs.text.TryWrite(context, text));
        CHECK(refs.text.GetMutablePtr<String>(context)->View() == LongText);
    });
    GlobalsTree tree(onTask);
    REQUIRE(tree.ready);
    allocator = &tree.exec.scene.env.allocator;
    state_tree_test::TreeLiveAllocator counted(*allocator);
    live = &counted;
    {
        ExecRun run(tree.exec.Build(), counted);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(calls == 1);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(counted.live == 0);
}

// 묶음의 struct 배열은 원소마다 옮긴다. 어느 할당이 실패해도 OutOfMemory이고, 길이를 바꾼 뒤의
// 실패면 앞 원소만 새 값이다. 읽기 실패도 OutOfMemory다.
TEST(StateTreePropertyRef_ExecArrayFailure) {
    state_tree_test::TreeLiveAllocator* live = nullptr;
    Allocator* allocator = nullptr;
    bool written = false;
    bool partial = false;
    uint32 writeFailures = 0;
    uint32 readFailures = 0;
    bool read = false;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        const StateTreePropertyRef& ref = context.InstanceDataAs<PropertyRefData>(node)->lines;
        const Array<PropertyRefLine> empty(*allocator);
        Array<PropertyRefLine> lines(*allocator);
        REQUIRE(FillLines(lines, *allocator));
        // 저장소가 아직 없는 배열: 첫 할당이 배열이고, 실패하면 길이도 그대로다.
        live->FailOnce(1);
        CHECK(FailsWith(ref.TryWrite(context, lines), ErrorCode::OutOfMemory));
        live->FailFrom(0);
        Array<PropertyRefLine> untouched(*allocator);
        CHECK(ref.TryRead(context, untouched) && untouched.IsEmpty());
        // 비워도 저장소는 남으므로, 한 번 쓰고 나면 아래 할당은 줄마다의 문자열뿐이다.
        REQUIRE(ref.TryWrite(context, lines));
        for (uint64 attempt = 1; attempt <= MaxFailureAttempts && !written; ++attempt) {
            REQUIRE(ref.TryWrite(context, empty));
            live->FailOnce(attempt);
            const Result<void> result = ref.TryWrite(context, lines);
            live->FailFrom(0);
            Array<PropertyRefLine> seen(*allocator);
            REQUIRE(ref.TryRead(context, seen));
            written = result.IsOk();
            writeFailures += written ? 0 : 1;
            CHECK(written ? HasLines(seen) : result.Error() == ErrorCode::OutOfMemory);
            partial = partial || (!written && seen.Size() == LineCount &&
                                  seen[0].text.View() == LongText && seen[1].text.IsEmpty());
        }

        for (uint64 attempt = 1; attempt <= MaxFailureAttempts && !read; ++attempt) {
            Array<PropertyRefLine> out(*live);
            live->FailOnce(attempt);
            const Result<void> result = ref.TryRead(context, out);
            live->FailFrom(0);
            read = result.IsOk();
            CHECK(read ? HasLines(out) : result.Error() == ErrorCode::OutOfMemory);
            readFailures += read ? 0 : 1;
        }
    });
    GlobalsTree tree(onTask);
    REQUIRE(tree.ready);
    allocator = &tree.exec.scene.env.allocator;
    state_tree_test::TreeLiveAllocator counted(*allocator);
    live = &counted;
    {
        ExecRun run(tree.exec.Build(), counted);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(written && partial);
        CHECK(writeFailures == LineCount);
        // 배열 하나와 줄마다 문자열 하나를 할당한다.
        CHECK(read && readFailures == LineCount + 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(counted.live == 0);
}

} // namespace state_tree_property_ref_exec_tests_file

} // namespace rocks::test
