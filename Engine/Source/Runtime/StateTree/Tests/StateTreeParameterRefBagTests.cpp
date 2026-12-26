#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <StateTreeTestFixtures/ParameterRefListData.generated.h>
#include <StateTreeTestFixtures/ParameterRefListData.h>

// 노드에 둔 매개변수 ref로 매개변수 묶음의 멤버와 값을 주고받는 시험이다(Docs/Design/StateTree
// 13.11절, SR7d): 형식마다 읽기·쓰기, C++ 배열과 bit, 오류.
namespace rocks::test {

namespace state_tree_parameter_ref_bag_tests_file {

namespace {

using namespace state_tree_parameter_ref_test;
using state_tree_fixture::ParameterRefListData;
using Type = PropertyBagPropertyType;
using Container = PropertyBagContainerType;

constexpr int32 WrittenCount = 41;
constexpr double WrittenReal = 2.5;
constexpr usize ListLength = 3;
constexpr StringView WrittenText =
    "a text that is longer than any inline string buffer in the engine, so copying it allocates";

// 묶음의 멤버 번호이자 노드의 ref 번호다.
enum Member : usize {
    CountMember,
    RealMember,
    FlagMember,
    ModeMember,
    TextMember,
    InnerMember,
    CountsMember,
    ModesMember,
    LabelsMember,
    MemberCount
};

TypeId ModeType() noexcept {
    return GeneratedType<TestContextEnum>::Id();
}

TypeId LabelType() noexcept {
    return GeneratedType<TestContextValue>::Id();
}

// 모든 멤버가 기본값인 묶음이다.
bool MakeValues(ExecScene& exec, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Count", Type::Int32},
                                 {"Real", Type::Float32},
                                 {"Flag", Type::Bool},
                                 {"Mode", Type::Enum, ModeType()},
                                 {"Text", Type::String},
                                 {"Inner", Type::Struct, LabelType()},
                                 {"Counts", Type::Int32, TypeId{}, Container::Array},
                                 {"Modes", Type::Enum, ModeType(), Container::Array},
                                 {"Labels", Type::Struct, LabelType(), Container::Array}};
    static_assert(sizeof(members) / sizeof(members[0]) == MemberCount);
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out);
}

int32 LabelAt(usize index) noexcept {
    return static_cast<int32>(index) * 10 + 1;
}

int64 CountAt(usize index) noexcept {
    return static_cast<int64>(index) + 5;
}

// Second부터 번갈아 온다.
int64 ModeAt(usize index) noexcept {
    return static_cast<int64>(index % 2 == 0 ? TestContextEnum::Second : TestContextEnum::First);
}

bool AddNumber(PropertyBagArrayRef& list, ValueKind kind, TypeId type, int64 number) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    value.kind = kind;
    value.type = type;
    value.signedInteger = number;
    value.unsignedInteger = static_cast<uint64>(number);
    return list.AddValue(value).IsOk();
}

bool NumberIs(const PropertyBagArrayView& list, usize index, int64 number) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    return list.GetValue(index, value).IsOk() && value.signedInteger == number;
}

// 값을 채운다. 배열은 ListLength개다.
bool Fill(PropertyBag& bag) noexcept {
    TestContextValue inner;
    inner.value = WrittenCount + 1;
    auto counts = bag.GetMutableArray("Counts");
    auto modes = bag.GetMutableArray("Modes");
    auto labels = bag.GetMutableArray("Labels");
    if (!bag.SetInt64("Count", WrittenCount) || !bag.SetFloat64("Real", WrittenReal) ||
        !bag.SetBool("Flag", true) ||
        !bag.SetEnum("Mode", ModeType(), static_cast<int64>(TestContextEnum::Second)) ||
        !bag.SetString("Text", WrittenText) || !bag.SetStruct("Inner", LabelType(), &inner) ||
        !counts || !modes || !labels) {
        return false;
    }

    for (usize index = 0; index < ListLength; ++index) {
        TestContextValue label;
        label.value = LabelAt(index);
        if (!AddNumber(counts.Value(), ValueKind::Int32, TypeId{}, CountAt(index)) ||
            !AddNumber(modes.Value(), ValueKind::Enum, ModeType(), ModeAt(index)) ||
            !labels.Value().AddStruct(LabelType(), &label)) {
            return false;
        }
    }

    return true;
}

// bag이 Fill의 값인지다.
bool IsFilled(const PropertyBag& bag) noexcept {
    const auto inner = bag.GetStruct("Inner", LabelType());
    const auto counts = bag.GetArray("Counts");
    const auto modes = bag.GetArray("Modes");
    const auto labels = bag.GetArray("Labels");
    if (bag.GetInt64("Count").Value() != WrittenCount ||
        bag.GetFloat64("Real").Value() != WrittenReal || !bag.GetBool("Flag").Value() ||
        bag.GetEnum("Mode", ModeType()).Value() != static_cast<int64>(TestContextEnum::Second) ||
        bag.GetString("Text").Value() != WrittenText ||
        static_cast<const TestContextValue*>(inner.Value())->value != WrittenCount + 1 ||
        counts.Value().Num() != ListLength || modes.Value().Num() != ListLength ||
        labels.Value().Num() != ListLength) {
        return false;
    }

    for (usize index = 0; index < ListLength; ++index) {
        const auto label = labels.Value().GetStruct(index, LabelType());
        if (static_cast<const TestContextValue*>(label.Value())->value != LabelAt(index) ||
            !NumberIs(counts.Value(), index, CountAt(index)) ||
            !NumberIs(modes.Value(), index, ModeAt(index))) {
            return false;
        }
    }

    return true;
}

// 멤버마다 가리킬 형식이다.
bool AddEntries(ParameterRefListData& data) noexcept {
    const StateTreeParameterRef entries[] = {StateTreeParameterRef::To<int32>(),
                                             StateTreeParameterRef::To<float>(),
                                             StateTreeParameterRef::To<bool>(),
                                             StateTreeParameterRef::To<TestContextEnum>(),
                                             StateTreeParameterRef::To<String>(),
                                             StateTreeParameterRef::To<TestContextValue>(),
                                             StateTreeParameterRef::To<Array<int32>>(),
                                             StateTreeParameterRef::To<Array<TestContextEnum>>(),
                                             StateTreeParameterRef::To<Array<TestContextValue>>()};
    static_assert(sizeof(entries) / sizeof(entries[0]) == MemberCount);
    for (const StateTreeParameterRef& entry : entries) {
        if (!data.entries.TryPushBack(entry)) {
            return false;
        }
    }

    return true;
}

bool FailsWith(const Result<void>& result, ErrorCode code) noexcept {
    return !result && result.Error() == code;
}

// Root의 task From과 To다. To의 ref는 시험이 묶는다.
struct ListTree {
    explicit ListTree(PropertyRefCallback& callback) noexcept
        : exec(1), source(exec.scene.env.allocator), target(exec.scene.env.allocator) {
        const ObjectHandle root = exec.Root("Root");
        from = AddRefTask(exec, root, "From", source);
        to = AddRefTask(exec, root, "To", target, &callback);
        StateTree* const tree = exec.Get<StateTree>(exec.tree);
        ready = exec.scene.registered && from != Guid{} && to != Guid{} && tree != nullptr &&
                AddEntries(target) && MakeValues(exec, tree->parameters);
        if (ready) {
            globals = exec.scene.NextId();
            tree->parametersId = globals;
        }
    }

    bool Refer(const Guid& id, StateTreeBindingSegment segment, Member member) noexcept {
        const StateTreeBindingSegment path[] = {
            FieldSegment<ParameterRefListData>(exec, "entries", static_cast<int32>(member))};
        return BindPath(exec, id, Segments(&segment, 1), to, Segments(path));
    }

    ExecScene exec;
    ParameterRefListData source;
    ParameterRefListData target;
    Guid from;
    Guid to;
    Guid globals;
    bool ready = false;
};

} // namespace

// 매개변수 묶음의 종류마다 쓰고, 다른 묶음에 다시 읽는다. 길이가 다른 배열도 맞춘다.
TEST(StateTreeParameterRef_BagValues) {
    uint32 calls = 0;
    ListTree* tree = nullptr;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        const auto& data = *context.InstanceDataAs<ParameterRefListData>(node);
        TypeRegistry& types = tree->exec.scene.registry.Types();
        PropertyBag written;
        PropertyBag read;
        REQUIRE(MakeValues(tree->exec, written) && Fill(written));
        REQUIRE(MakeValues(tree->exec, read));
        auto labels = read.GetMutableArray("Labels");
        REQUIRE(labels && labels.Value().AddDefault());
        for (usize index = 0; index < MemberCount; ++index) {
            const StateTreeParameterRef& entry = data.entries[index];
            CHECK(entry.HasValue(context));
            CHECK(entry.TryWrite(context, types, written, BagField(index)));
            CHECK(entry.TryRead(context, types, read, BagField(index)));
        }

        CHECK(IsFilled(read) && IsFilled(written));
    });
    ListTree made(onTask);
    REQUIRE(made.ready);
    tree = &made;
    for (usize index = 0; index < MemberCount; ++index) {
        REQUIRE(made.Refer(made.globals, state_tree_binding_test::Segment(BagField(index)),
                           static_cast<Member>(index)));
    }

    ExecRun run(made.exec.Build(), made.exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == StateTreeRunStatus::Running);
    CHECK(calls == 1);
    CHECK(IsFilled(run.data.GlobalParameters()));
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
}

// 가리킨 자리가 C++ 배열이나 bit여도 묶음의 멤버와 주고받는다. 묶음의 enum·struct 배열은 C++ 배열과
// 저장 방식이 다르다. bit는 이웃을 건드리지 않는다.
TEST(StateTreeParameterRef_BagAndNativeValues) {
    uint32 calls = 0;
    ListTree* tree = nullptr;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        const auto& data = *context.InstanceDataAs<ParameterRefListData>(node);
        TypeRegistry& types = tree->exec.scene.registry.Types();
        PropertyBag bag;
        REQUIRE(MakeValues(tree->exec, bag));
        const auto readBack = [&](Member member) noexcept {
            const StateTreeParameterRef& entry = data.entries[member];
            CHECK(entry.TryRead(context, types, bag, BagField(member)));
        };
        readBack(FlagMember);
        readBack(ModesMember);
        readBack(LabelsMember);
        CHECK(bag.GetBool("Flag").Value());
        const auto modes = bag.GetArray("Modes");
        REQUIRE(modes && modes.Value().Num() == 1);
        CHECK(NumberIs(modes.Value(), 0, static_cast<int64>(TestContextEnum::Second)));
        const auto labels = bag.GetArray("Labels").Value().GetStruct(1, LabelType());
        REQUIRE(labels);
        CHECK(static_cast<const TestContextValue*>(labels.Value())->value == LabelAt(1));

        PropertyBag filled;
        REQUIRE(MakeValues(tree->exec, filled) && Fill(filled) && filled.SetBool("Flag", false));
        for (const Member member : {FlagMember, ModesMember, LabelsMember}) {
            CHECK(data.entries[member].TryWrite(context, types, filled, BagField(member)));
        }
    });
    ListTree made(onTask);
    REQUIRE(made.ready);
    tree = &made;
    made.source.flag = 1;
    made.source.neighbor = 1;
    REQUIRE(made.source.modes.TryPushBack(TestContextEnum::Second));
    for (usize index = 0; index < ListLength - 1; ++index) {
        TestContextValue label;
        label.value = LabelAt(index);
        REQUIRE(made.source.labels.TryPushBack(label));
    }

    // 묶지 않은 나머지 ref는 배열의 원소라 컴파일러가 알리지 않는다.
    REQUIRE(
        made.Refer(made.from, FieldSegment<ParameterRefListData>(made.exec, "flag"), FlagMember));
    REQUIRE(
        made.Refer(made.from, FieldSegment<ParameterRefListData>(made.exec, "modes"), ModesMember));
    REQUIRE(made.Refer(made.from, FieldSegment<ParameterRefListData>(made.exec, "labels"),
                       LabelsMember));
    ExecRun run(made.exec.Build(), made.exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == StateTreeRunStatus::Running);
    CHECK(calls == 1);
    const auto* const written = InstanceOf<ParameterRefListData>(run, made.from);
    REQUIRE(written != nullptr);
    CHECK(written->flag == 0 && written->neighbor == 1);
    REQUIRE(written->modes.Size() == ListLength && written->labels.Size() == ListLength);
    CHECK(written->modes[0] == TestContextEnum::Second);
    CHECK(written->modes[1] == TestContextEnum::First);
    CHECK(written->labels[2].value == LabelAt(2));
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
}

// 묶지 않은 ref, 묶음에 없는 멤버, 형식이 다른 멤버, 콜백 밖이다. 값은 그대로다.
TEST(StateTreeParameterRef_BagErrors) {
    uint32 calls = 0;
    ListTree* tree = nullptr;
    StateTreeParameterRef kept;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        const auto& data = *context.InstanceDataAs<ParameterRefListData>(node);
        TypeRegistry& types = tree->exec.scene.registry.Types();
        PropertyBag bag;
        REQUIRE(MakeValues(tree->exec, bag) && Fill(bag));
        const StateTreeParameterRef& unbound = data.entries[RealMember];
        CHECK(!unbound.HasValue(context));
        CHECK(FailsWith(unbound.TryRead(context, types, bag, BagField(RealMember)),
                        ErrorCode::NotReady));
        CHECK(FailsWith(unbound.TryWrite(context, types, bag, BagField(RealMember)),
                        ErrorCode::NotReady));

        const StateTreeParameterRef& count = data.entries[CountMember];
        kept = count;
        CHECK(FailsWith(count.TryRead(context, types, bag, BagField(MemberCount)),
                        ErrorCode::InvalidArgument));
        CHECK(FailsWith(count.TryRead(context, types, bag, BagField(RealMember)),
                        ErrorCode::TypeMismatch));
        CHECK(FailsWith(count.TryWrite(context, types, bag, BagField(CountsMember)),
                        ErrorCode::TypeMismatch));
        CHECK(IsFilled(bag));
    });
    ListTree made(onTask);
    REQUIRE(made.ready);
    tree = &made;
    REQUIRE(made.Refer(made.globals, state_tree_binding_test::Segment(BagField(CountMember)),
                       CountMember));
    ExecRun run(made.exec.Build(), made.exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == StateTreeRunStatus::Running);
    CHECK(calls == 1);
    CHECK(run.data.GlobalParameters().GetInt64("Count").Value() == 0);

    PropertyBag bag;
    REQUIRE(MakeValues(made.exec, bag));
    CHECK(kept.index.IsValid() && !kept.HasValue(run.context));
    CHECK(FailsWith(
        kept.TryRead(run.context, made.exec.scene.registry.Types(), bag, BagField(CountMember)),
        ErrorCode::NotReady));
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
}

} // namespace state_tree_parameter_ref_bag_tests_file

} // namespace rocks::test
