#include "StateTreeCompileMessages.h"
#include "StateTreePropertyRefTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeExternalDataDesc.h>

// property ref 컴파일 시험이다(Docs/Design/StateTree 8.7·8.8절, SR2c3): 가리킬 수 있는 소스, 형식,
// 자리 나누기, 연쇄, 진단.
namespace rocks::test {

namespace state_tree_property_ref_compile_tests_file {

namespace {

using namespace state_tree_property_ref_test;
using namespace state_tree_test;
using state_tree_fixture::BindingEvaluator;
using state_tree_fixture::BindingUsageData;
using state_tree_fixture::TestDerivedContextValue;

constexpr int32 GlobalValue = 5;
constexpr int32 StateValue = 2;

// 시험이 쓰는 진단 하나의 수가 다르면 case 번호와 함께 실패로 남긴다.
void CheckCase(usize index, bool passed) noexcept {
    if (passed) {
        return;
    }

    char message[64];
    FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
    text.AppendFormat("property reference case {}", index);
    message[text.View().ByteCount()] = 0;
    RecordFailure(message, __FILE__, __LINE__);
}

// 뿌리 Root[매개변수·condition RC·task RT·RT2] 아래 A[condition AC·task AT]와 B[task BT]다. 전역
// 매개변수와 evaluator E·전역 task GT가 있다. ref를 묶는 쪽은 AT(PropertyRefData)이고 나머지 task는
// PropertyRefSourceData다.
struct RefTree {
    RefTree() noexcept : exec(1), source(exec.scene.env.allocator) {
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle b = exec.Child(root, "B");
        stateRoot = root;
        globals = AddGlobals(exec, GlobalValue);
        rootParameters = AddParameters(exec, root, StateValue);
        const ObjectHandle evaluatorNode = state_tree_binding_test::BindingNode<BindingEvaluator>(
            exec.scene, exec.tree, "E", &source);
        if (!exec.scene.Add(exec.tree, &StateTree::evaluators, evaluatorNode)) {
            return;
        }

        evaluator = IdOf<BindingEvaluator>(exec, evaluatorNode);
        globalTask = AddRefTask(exec, ObjectHandle{}, "GT", source);
        rootCondition = AddRefCondition(exec, root, "RC", source);
        rootTask = AddRefTask(exec, root, "RT", source);
        secondTask = AddRefTask(exec, root, "RT2", source);
        aCondition = AddRefCondition(exec, a, "AC", target);
        aTask = AddRefTask(exec, a, "AT", target);
        bTask = AddRefTask(exec, b, "BT", source);
        for (const Guid& id : {globals, rootParameters, evaluator, globalTask, rootCondition,
                               rootTask, secondTask, aCondition, aTask, bTask}) {
            if (id == Guid{}) {
                return;
            }
        }

        ready = exec.scene.registered;
    }

    void ClearBindings() noexcept {
        exec.Get<StateTree>(exec.tree)->bindings.Clear();
    }

    // PropertyRefSourceData 노드 from의 source 멤버 → PropertyRefData 노드 to의 target ref다.
    bool Refer(Guid from, StringView sourceName, Guid to, StringView targetName) noexcept {
        const StateTreeBindingSegment sourcePath[] = {
            FieldSegment<PropertyRefSourceData>(exec, sourceName)};
        return Refer(from, Segments(sourcePath), to, targetName);
    }

    bool Refer(Guid from, Segments sourcePath, Guid to, StringView targetName) noexcept {
        const StateTreeBindingSegment targetPath[] = {
            FieldSegment<PropertyRefData>(exec, targetName)};
        return BindPath(exec, from, sourcePath, to, Segments(targetPath));
    }

    ExecScene exec;
    PropertyRefSourceData source;
    PropertyRefData target;
    ObjectHandle stateRoot;
    Guid globals;
    Guid rootParameters;
    Guid evaluator;
    Guid globalTask;
    Guid rootCondition;
    Guid rootTask;
    Guid secondTask;
    Guid aCondition;
    Guid aTask;
    Guid bTask;
    bool ready = false;
};

} // namespace

// 가리킬 수 있는 것은 매개변수와, 경로 어딘가에 BindOutput이 있는 노드 멤버뿐이다. 앞서 갱신되는
// 규칙은 복사와 같다.
TEST(StateTreePropertyRef_CompileSources) {
    RefTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    const StateTreeExternalDataDesc descs[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                exec.scene.NextId(),
                                                StateTreeExternalDataRequirement::Required}};
    exec.scene.Schema(exec.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(exec, "result")};
    const StateTreeBindingSegment plain[] = {FieldSegment<PropertyRefSourceData>(exec, "plain")};
    const StateTreeBindingSegment innerOutput[] = {
        FieldSegment<PropertyRefSourceData>(exec, "usage"),
        FieldSegment<BindingUsageData>(exec, "result")};
    const StateTreeBindingSegment innerPlain[] = {
        FieldSegment<PropertyRefSourceData>(exec, "usage"),
        FieldSegment<BindingUsageData>(exec, "plain")};
    const StateTreeBindingSegment contextMember[] = {FieldSegment<TestContextValue>(exec, "value")};
    struct Case {
        Guid source;
        Segments path;
        Guid target;
        // 기대 진단이다(null이면 빌드가 성공한다).
        const char* error;
    };

    const Case cases[] = {{tree.globals, bag, tree.aTask, nullptr},
                          {tree.rootParameters, bag, tree.aTask, nullptr},
                          {tree.rootParameters, bag, tree.aCondition, nullptr},
                          {tree.evaluator, result, tree.aTask, nullptr},
                          {tree.evaluator, plain, tree.aTask, ReferenceSourceTemplate},
                          {tree.globalTask, result, tree.aTask, nullptr},
                          {tree.rootTask, result, tree.aTask, nullptr},
                          {tree.rootTask, result, tree.aCondition, nullptr},
                          {tree.rootTask, innerOutput, tree.aTask, nullptr},
                          {tree.rootTask, innerPlain, tree.aTask, ReferenceSourceTemplate},
                          {tree.rootTask, plain, tree.aTask, ReferenceSourceTemplate},
                          {tree.rootTask, {}, tree.aTask, ReferenceSourceTemplate},
                          {descs[0].id, contextMember, tree.aTask, ReferenceSourceTemplate},
                          {tree.bTask, result, tree.aTask, SourceNotUpdatedTemplate},
                          {tree.rootCondition, result, tree.aTask, SourceNotUpdatedTemplate}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& item = cases[index];
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        tree.ClearBindings();
        REQUIRE(tree.Refer(item.source, item.path, item.target, "count"));
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        if (item.error != nullptr) {
            CheckCase(index,
                      templ.Get() == nullptr && logs.Count(LogLevel::Error, item.error) == 1);
            continue;
        }

        const bool built = templ.Get() != nullptr && templ->PropertyReferences().Size() == 1 &&
                           templ->Copies().IsEmpty() &&
                           DefaultsOf<PropertyRefData>(*templ, item.target).count.IsBound() &&
                           !DefaultsOf<PropertyRefData>(*templ, item.target).number.IsBound();
        CheckCase(index, built);
    }
}

// 형식은 받는 형식 하나와 정확히 같아야 한다. 승격·파생·enum의 정수는 받지 않는다.
TEST(StateTreePropertyRef_CompileTypes) {
    RefTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    using Type = PropertyBagPropertyType;
    using Container = PropertyBagContainerType;
    const TypeId enumType = GeneratedType<TestContextEnum>::Id();
    const TypeId structType = GeneratedType<TestContextValue>::Id();
    const TypeId objectType = GeneratedType<TestContextObject>::Id();
    const BagMember members[] = {
        {"Wide", Type::Int64},
        {"Amount", Type::Float32},
        {"Flag", Type::Bool},
        {"Mode", Type::Enum, enumType},
        {"Text", Type::String},
        {"Inner", Type::Struct, structType},
        {"Derived", Type::Struct, GeneratedType<TestDerivedContextValue>::Id()},
        {"Owner", Type::Object, objectType},
        {"Soft", Type::SoftObject, objectType},
        {"Counts", Type::Int32, TypeId{}, Container::Array},
        {"Modes", Type::Enum, enumType, Container::Array},
        {"Labels", Type::Struct, structType, Container::Array},
        {"Byte", Type::UInt8}};
    REQUIRE(MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members,
                    exec.Get<StateTree>(exec.tree)->parameters));
    using Kind = StateTreeCopyKind;
    struct Case {
        usize member;
        StringView target;
        bool accepted;
        Kind kind = Kind::Plain;
    };

    const Case cases[] = {{0, "count", false},
                          {0, "number", false},
                          {1, "number", true, Kind::Plain},
                          {1, "count", false},
                          {2, "flag", true, Kind::Plain},
                          {3, "mode", true, Kind::Plain},
                          {12, "mode", false},
                          {3, "count", false},
                          {4, "text", true, Kind::Complex},
                          {5, "inner", true, Kind::Complex},
                          {6, "derived", true, Kind::Complex},
                          {6, "inner", false},
                          {5, "derived", false},
                          {7, "owner", true, Kind::Complex},
                          {8, "softOwner", true, Kind::Complex},
                          {8, "owner", false},
                          {9, "counts", true, Kind::Complex},
                          {9, "count", false},
                          {10, "modes", true, Kind::PromoteArray},
                          {11, "labels", true, Kind::PromoteArray},
                          {10, "labels", false}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& item = cases[index];
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        tree.ClearBindings();
        const StateTreeBindingSegment path[] = {
            state_tree_binding_test::Segment(BagField(item.member))};
        REQUIRE(tree.Refer(tree.globals, Segments(path), tree.aTask, item.target));
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        const uint32 rejected = logs.Count(LogLevel::Error, ReferenceTypeTemplate);
        if (item.accepted) {
            CheckCase(index, rejected == 0 && templ.Get() != nullptr &&
                                 templ->PropertyReferences().Size() == 1 &&
                                 templ->PropertyReferences()[0].kind == item.kind);
        } else {
            CheckCase(index, rejected == 1 && templ.Get() == nullptr);
        }
    }

    // 묶음 통째는 어느 ref도 받지 않는다. 노드 struct 멤버의 파생도 같다.
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.globals, Segments(), tree.aTask, "inner"));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceTypeTemplate) == 1);
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.rootTask, "derived", tree.aTask, "inner"));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceTypeTemplate) == 2);
}

// 같은 자리는 번호 하나를 나누고, 번호는 대상 노드 순·에셋 순이다. bit 멤버 둘은 다른 자리다. 같은
// 에셋을 두 번 빌드하면 같다.
TEST(StateTreePropertyRef_CompileSharing) {
    RefTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment bag[] = {BagValue()};
    // condition 번호가 task보다 뒤라 먼저 더해도 뒤에 풀린다.
    REQUIRE(tree.Refer(tree.rootTask, "done", tree.aCondition, "flag"));
    REQUIRE(tree.Refer(tree.rootTask, "result", tree.aCondition, "count"));
    REQUIRE(tree.Refer(tree.rootTask, "ready", tree.aTask, "flag"));
    REQUIRE(tree.Refer(tree.rootTask, "result", tree.aTask, "count"));
    REQUIRE(tree.Refer(tree.globals, Segments(bag), tree.aTask, "number"));
    const SharedPtr<const StateTreeTemplate> first = tree.exec.Build();
    const SharedPtr<const StateTreeTemplate> second = tree.exec.Build();
    REQUIRE(first.Get() != nullptr && second.Get() != nullptr);
    const StateTreeTemplate& templ = *first;
    const PropertyRefData& task = DefaultsOf<PropertyRefData>(templ, tree.aTask);
    const PropertyRefData& condition = DefaultsOf<PropertyRefData>(templ, tree.aCondition);
    CHECK(task.flag.index.value == 0 && task.count.index.value == 1);
    CHECK(task.number.index.value == 2);
    CHECK(condition.count.index == task.count.index);
    CHECK(condition.flag.index.value == 3);
    REQUIRE(templ.PropertyReferences().Size() == 4);
    CHECK(templ.PropertyReferences()[0].kind == StateTreeCopyKind::Bit);
    CHECK(templ.PropertyReferences()[2].sourceHandle.source ==
          StateTreeDataSourceType::GlobalParameterData);
    CHECK(templ.PropertyReferences()[2].source.slotAccess != nullptr);
    // 에셋 값은 그대로다(컴파일은 template 기본값에만 쓴다).
    CHECK(!tree.target.count.IsBound());

    REQUIRE(second->PropertyReferences().Size() == templ.PropertyReferences().Size());
    for (usize index = 0; index < templ.PropertyReferences().Size(); ++index) {
        const StateTreePropertyReference& left = templ.PropertyReferences()[index];
        const StateTreePropertyReference& right = second->PropertyReferences()[index];
        CHECK(left.sourceHandle == right.sourceHandle && left.type == right.type);
        CHECK(left.kind == right.kind && left.source.stepsBegin == right.source.stepsBegin);
    }

    CHECK(DefaultsOf<PropertyRefData>(*second, tree.aTask).number.index == task.number.index);
}

// 배열의 다른 원소와 배열 통째는 서로 다른 자리이고, 같은 원소는 번호 하나다.
TEST(StateTreePropertyRef_CompileElements) {
    RefTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment first[] = {
        FieldSegment<PropertyRefSourceData>(tree.exec, "counts", 0)};
    const StateTreeBindingSegment second[] = {
        FieldSegment<PropertyRefSourceData>(tree.exec, "counts", 1)};
    REQUIRE(tree.Refer(tree.rootTask, Segments(first), tree.aTask, "count"));
    REQUIRE(tree.Refer(tree.rootTask, Segments(second), tree.aTask, "number"));
    REQUIRE(tree.Refer(tree.rootTask, "counts", tree.aTask, "counts"));
    REQUIRE(tree.Refer(tree.rootTask, Segments(second), tree.aCondition, "count"));
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->PropertyReferences().Size() == 3);
    const PropertyRefData& task = DefaultsOf<PropertyRefData>(*templ, tree.aTask);
    CHECK(task.count.index != task.number.index);
    CHECK(task.counts.index != task.count.index && task.counts.index != task.number.index);
    CHECK(DefaultsOf<PropertyRefData>(*templ, tree.aCondition).count.index == task.number.index);
}

// ref가 첫 단계 멤버가 아니어도 묶는다. 안쪽 ref는 묶지 않아도 알리지 않고, 용도 플래그는 ref
// 멤버의 것만 본다. 기본값에 없는 배열 원소의 ref는 묶을 수 없다.
TEST(StateTreePropertyRef_CompileNested) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    PropertyRefNestedData nested(exec.scene.env.allocator);
    REQUIRE(nested.items.TryPushBack(PropertyRefRequiredData{}));
    const Guid globals = AddGlobals(exec, GlobalValue);
    const Guid task = AddRefTask(exec, exec.Root("Root"), "T", nested);
    REQUIRE(globals != Guid{} && task != Guid{});
    CHECK(exec.scene.Build(exec.tree));

    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment count = FieldSegment<PropertyRefRequiredData>(exec, "count");
    const StateTreeBindingSegment input[] = {FieldSegment<PropertyRefNestedData>(exec, "input"),
                                             count};
    const StateTreeBindingSegment item[] = {FieldSegment<PropertyRefNestedData>(exec, "items", 0),
                                            count};
    REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(input)));
    REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(item)));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    const PropertyRefNestedData& built = DefaultsOf<PropertyRefNestedData>(*templ, task);
    CHECK(templ->PropertyReferences().Size() == 1);
    REQUIRE(built.items.Size() == 1);
    CHECK(built.input.count.IsBound() && built.items[0].count.index == built.input.count.index);

    exec.Get<StateTree>(exec.tree)->bindings.Clear();
    const StateTreeBindingSegment missing[] = {
        FieldSegment<PropertyRefNestedData>(exec, "items", 1), count};
    REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(missing)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceNotInDefaultTemplate) == 1);

    exec.Get<StateTree>(exec.tree)->bindings.Clear();
    const StateTreeBindingSegment flagged[] = {FieldSegment<PropertyRefNestedData>(exec, "bad"),
                                               FieldSegment<PropertyRefBadData>(exec, "input")};
    REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(flagged)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceUsageTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == 0);
}

// 앞 노드의 ref를 가리키면 그 번호를 이어 쓴다. 두 단계도 된다. 묶이지 않은 ref를 가리키면 선택
// ref는 묶이지 않은 채고 필수 ref는 Error다.
TEST(StateTreePropertyRef_CompileChain) {
    RefTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment chain[] = {FieldSegment<PropertyRefSourceData>(exec, "chain")};
    REQUIRE(tree.Refer(tree.secondTask, "chain", tree.aTask, "count"));
    REQUIRE(BindPath(exec, tree.rootTask, Segments(chain), tree.secondTask, Segments(chain)));
    REQUIRE(BindPath(exec, tree.globals, Segments(bag), tree.rootTask, Segments(chain)));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->PropertyReferences().Size() == 1);
    const StateTreeIndex16 index =
        DefaultsOf<PropertyRefSourceData>(*templ, tree.rootTask).chain.index;
    CHECK(index.IsValid());
    CHECK(DefaultsOf<PropertyRefSourceData>(*templ, tree.secondTask).chain.index == index);
    CHECK(DefaultsOf<PropertyRefData>(*templ, tree.aTask).count.index == index);

    // 소스 ref가 받는 형식(int32)을 대상(String)이 받지 않는다.
    tree.ClearBindings();
    REQUIRE(BindPath(exec, tree.globals, Segments(bag), tree.rootTask, Segments(chain)));
    REQUIRE(tree.Refer(tree.rootTask, "chain", tree.aTask, "text"));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceTypeTemplate) == 1);

    // 소스 ref의 형식(int32·float) 가운데 하나만 대상(int32)이 받으면 안 된다. 반대는 된다.
    const Guid wide = AddRefTask(exec, tree.stateRoot, "RT3", tree.target);
    REQUIRE(wide != Guid{});
    const StateTreeBindingSegment wideNumber[] = {FieldSegment<PropertyRefData>(exec, "number")};
    const StateTreeBindingSegment wideCount[] = {FieldSegment<PropertyRefData>(exec, "count")};
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.globals, Segments(bag), wide, "number"));
    REQUIRE(tree.Refer(wide, Segments(wideNumber), tree.aTask, "count"));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceTypeTemplate) == 2);
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.globals, Segments(bag), wide, "count"));
    REQUIRE(tree.Refer(wide, Segments(wideCount), tree.aTask, "number"));
    const SharedPtr<const StateTreeTemplate> widened = exec.Build();
    REQUIRE(widened.Get() != nullptr);
    CHECK(DefaultsOf<PropertyRefData>(*widened, tree.aTask).number.IsBound());

    // 묶이지 않은 소스 ref. 에셋 기본값에 남은 옛 번호는 지운다.
    tree.target.count.index = StateTreeIndex16{3};
    tree.target.flag.index = StateTreeIndex16{3};
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.rootTask, "chain", tree.aTask, "count"));
    const SharedPtr<const StateTreeTemplate> unbound = exec.Build();
    REQUIRE(unbound.Get() != nullptr);
    CHECK(unbound->PropertyReferences().IsEmpty());
    CHECK(!DefaultsOf<PropertyRefData>(*unbound, tree.aTask).count.IsBound());
    CHECK(!DefaultsOf<PropertyRefData>(*unbound, tree.aTask).flag.IsBound());

    const PropertyRefRequiredData required;
    const Guid strict = AddRefTask(exec, tree.stateRoot, "RT4", required);
    REQUIRE(strict != Guid{});
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefRequiredData>(exec, "count")};
    tree.ClearBindings();
    REQUIRE(BindPath(exec, tree.rootTask, Segments(chain), strict, Segments(count)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceNotBoundTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == 0);
}

// 그 밖의 오류: 필수 ref 누락, 형식 없는 ref, 용도 플래그, 출력 대상, 보통 복사, 매개변수 속 ref.
TEST(StateTreePropertyRef_CompileErrors) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const StateTreeBindingSegment bag[] = {BagValue()};
    {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const PropertyRefRequiredData required;
        const Guid globals = AddGlobals(exec, GlobalValue);
        const Guid task = AddRefTask(exec, exec.Root("Root"), "T", required);
        REQUIRE(globals != Guid{} && task != Guid{});
        CHECK(!exec.scene.Build(exec.tree));
        CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == 1);
        const StateTreeBindingSegment count[] = {
            FieldSegment<PropertyRefRequiredData>(exec, "count")};
        REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(count)));
        CHECK(exec.scene.Build(exec.tree));
        CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == 1);
    }

    {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const PropertyRefBadData bad;
        const Guid globals = AddGlobals(exec, GlobalValue);
        const Guid task = AddRefTask(exec, exec.Root("Root"), "T", bad);
        REQUIRE(globals != Guid{} && task != Guid{});
        // 묶지 않아도 알린다: 용도 플래그, 형식 없는 ref는 필수다.
        CHECK(!exec.scene.Build(exec.tree));
        CHECK(logs.Count(LogLevel::Error, ReferenceUsageTemplate) == 1);
        CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == 2);
        const StateTreeBindingSegment input[] = {FieldSegment<PropertyRefBadData>(exec, "input")};
        const StateTreeBindingSegment untyped[] = {
            FieldSegment<PropertyRefBadData>(exec, "untyped")};
        REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(input)));
        REQUIRE(BindPath(exec, globals, Segments(bag), task, Segments(untyped)));
        CHECK(!exec.scene.Build(exec.tree));
        CHECK(logs.Count(LogLevel::Error, ReferenceUsageTemplate) == 2);
        CHECK(logs.Count(LogLevel::Error, ReferenceNoTypeTemplate) == 1);
        CHECK(logs.Count(LogLevel::Error, InputExpectedTemplate) == 0);
    }

    RefTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    const StateTreeBindingSegment chain[] = {FieldSegment<PropertyRefSourceData>(exec, "chain")};
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(exec, "result")};
    const StateTreeBindingSegment plain[] = {FieldSegment<PropertyRefSourceData>(exec, "plain")};
    // 출력 멤버의 소스가 ref다.
    REQUIRE(BindPath(exec, tree.rootTask, Segments(chain), tree.secondTask, Segments(result)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, OutputToReferenceTemplate) == 1);
    // ref를 보통 값으로 복사하지 않는다.
    tree.ClearBindings();
    REQUIRE(BindPath(exec, tree.rootTask, Segments(chain), tree.secondTask, Segments(plain)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, IncompatibleTemplate) == 1);

    // 매개변수 속 ref는 대상도 소스도 될 수 없다.
    const BagMember members[] = {
        {"Value", PropertyBagPropertyType::Int32},
        {"Ref", PropertyBagPropertyType::Struct, GeneratedType<StateTreePropertyRef>::Id()}};
    REQUIRE(MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members,
                    exec.Get<StateTreeState>(tree.stateRoot)->parameters));
    const StateTreeBindingSegment inBag[] = {state_tree_binding_test::Segment(BagField(1))};
    tree.ClearBindings();
    CHECK(exec.scene.Build(exec.tree));
    REQUIRE(BindPath(exec, tree.globals, Segments(bag), tree.rootParameters, Segments(inBag)));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceInParametersTemplate) == 1);
    tree.ClearBindings();
    REQUIRE(tree.Refer(tree.rootParameters, Segments(inBag), tree.aTask, "count"));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, ReferenceInParametersTemplate) == 2);
}

} // namespace state_tree_property_ref_compile_tests_file

} // namespace rocks::test
