#include "StateTreeCompileMessages.h"
#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

// 매개변수에 든 ref의 컴파일 시험이다(Docs/Design/StateTree 8.7절, SR4c2b): 저장하는 형식, 묶을 수
// 있는 소스, 간접 참조, 묶지 않은 ref, 놓을 수 없는 자리.
namespace rocks::test {

namespace state_tree_parameter_ref_compile_tests_file {

namespace {

using namespace state_tree_parameter_ref_test;
using namespace state_tree_test;

constexpr int32 RootValue = 3;

// To<T>가 저장하는 형식이 노드 ref의 형식과 같은지다.
template <class T>
bool Stores(StateTreeRefValueType value, bool array = false) noexcept {
    const StateTreeParameterRef made = StateTreeParameterRef::To<T>();
    const StateTreeParameterRef optional = StateTreeParameterRef::ToOptional<T>();
    return made.Type() == rocks::detail::StateTreePropertyRefTypeOf<T>() &&
           optional.Type() == made.Type() && made.valueType == value && made.isArray == array &&
           !made.optional && optional.optional && !made.index.IsValid();
}

// 상태 name의 매개변수 기본값에 든 type struct다(template 표).
const void* ValueIn(const StateTreeTemplate& templ, StringView name, const TypeId& type) noexcept {
    const StateTreeStateHandle state = state_tree_exec_test::StateNamed(templ, name);
    const StateTreeInstanceValue& value =
        templ.InstanceTemplates()[templ.States()[state.index].parameterTemplateIndex.value];
    const PropertyBag& bag =
        static_cast<const StateTreeCompactParameters*>(value.Data())->parameters;
    auto member = bag.GetStruct(ValueName, type);
    if (!member) {
        platform::Fatal("Test state parameters have another type");
    }

    return member.Value();
}

const StateTreeParameterRef& ReferenceOf(const StateTreeTemplate& templ, StringView name) noexcept {
    return *static_cast<const StateTreeParameterRef*>(
        ValueIn(templ, name, GeneratedType<StateTreeParameterRef>::Id()));
}

} // namespace

// To<T>는 노드 ref와 같은 형식을 값으로 저장한다. 종류가 없으면 빈 형식이다.
TEST(StateTreeParameterRef_Types) {
    using Value = StateTreeRefValueType;
    CHECK(Stores<bool>(Value::Bool));
    CHECK(Stores<uint8>(Value::UInt8) && Stores<int8>(Value::Int8));
    CHECK(Stores<uint16>(Value::UInt16) && Stores<int16>(Value::Int16));
    CHECK(Stores<uint32>(Value::UInt32) && Stores<int32>(Value::Int32));
    CHECK(Stores<uint64>(Value::UInt64) && Stores<int64>(Value::Int64));
    CHECK(Stores<float>(Value::Float32) && Stores<double>(Value::Float64));
    CHECK(Stores<Name>(Value::Name) && Stores<String>(Value::String));
    CHECK(Stores<TestContextEnum>(Value::Enum) && Stores<TestContextValue>(Value::Struct));
    CHECK(Stores<WeakObjectRef<TestContextObject>>(Value::Object));
    CHECK(Stores<SoftObjectRef<TestContextObject>>(Value::SoftObject));
    CHECK(Stores<ClassRef<TestContextObject>>(Value::Class));
    CHECK(Stores<Array<int32>>(Value::Int32, true));
    CHECK(Stores<Array<TestContextEnum>>(Value::Enum, true));

    StateTreeParameterRef none;
    CHECK(none.Type() == StateTreePropertyRefType{});
    none.isArray = true;
    CHECK(none.Type() == StateTreePropertyRefType{});
}

// 연결 상태의 ref는 가리킬 수 있는 자리와 앞서 풀린 노드 ref에 묶는다. 번호는 연결 상태의
// 기본값에만 쓴다.
TEST(StateTreeParameterRef_CompileSources) {
    enum class From : uint8 {
        Globals,
        RootParameters,
        Source,
        OwnTask
    };

    struct Case {
        From from;
        // Source의 멤버다.
        StringView field;
        // 기대 진단이다(null이면 빌드가 성공한다).
        const char* error;
    };

    const Case cases[] = {{From::Globals, "", nullptr},
                          {From::RootParameters, "", nullptr},
                          {From::Source, "result", nullptr},
                          {From::Source, "plain", ReferenceSourceTemplate},
                          {From::Source, "amount", ReferenceTypeTemplate},
                          {From::Source, "chain", ReferenceNotBoundTemplate},
                          {From::OwnTask, "", SourceNotUpdatedTemplate}};
    for (const Case& item : cases) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ReferenceTree tree;
        REQUIRE(tree.ready);
        const Guid rootParameters = AddParameters(tree, tree.root, RootValue);
        REQUIRE(rootParameters != Guid{});
        switch (item.from) {
        case From::Globals:
            REQUIRE(tree.Point(tree.globals, BagValue(), tree.own));
            break;
        case From::RootParameters:
            REQUIRE(tree.Point(rootParameters, BagValue(), tree.own));
            break;
        case From::Source:
            REQUIRE(tree.Point(tree.sourceTask, tree.SourceField(item.field), tree.own));
            break;
        case From::OwnTask:
            REQUIRE(
                tree.Point(IdOf<ProbeTask>(tree, tree.ct), ProbeField(tree, "value"), tree.own));
            break;
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        if (item.error != nullptr) {
            CHECK(templ.Get() == nullptr && logs.Count(LogLevel::Error, item.error) == 1);
            continue;
        }

        REQUIRE(templ.Get() != nullptr);
        REQUIRE(templ->PropertyReferences().Size() == 1);
        CHECK(!templ->PropertyReferences()[0].indirect && templ->Copies().IsEmpty());
        CHECK(ReferenceOf(*templ, "Call").index.IsValid());
        CHECK(!ReferenceOf(*templ, "Sub").index.IsValid());
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
    }
}

// 매개변수의 ref를 소스로 하면 그 자리를 가리키는 간접 참조다. 같은 자리는 번호 하나를 나눈다. 노드
// ref를 소스로 하면 그 번호를 그대로 쓴다.
TEST(StateTreeParameterRef_CompileIndirect) {
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const Guid rootReference = AddReference(tree, tree.root, StateTreeParameterRef::To<int32>());
    const Guid leaf = AddReference(tree, tree.x, StateTreeParameterRef::To<int32>());
    const Guid other = AddReference(tree, tree.b, StateTreeParameterRef::To<int32>());
    const Guid node = AddRefTask(tree, tree.sub, "Writer", tree.target);
    REQUIRE(rootReference != Guid{} && leaf != Guid{} && other != Guid{} && node != Guid{});
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment chain[] = {tree.SourceField("chain")};
    REQUIRE(BindPath(tree, tree.globals, Segments(bag), tree.sourceTask, Segments(chain)));
    REQUIRE(tree.Point(tree.globals, BagValue(), rootReference));
    REQUIRE(tree.Point(rootReference, BagValue(), tree.own));
    REQUIRE(tree.Point(tree.inner, BagValue(), leaf));
    REQUIRE(tree.Point(tree.sourceTask, tree.SourceField("chain"), other));
    REQUIRE(tree.Follow(tree.inner, node) && tree.Follow(tree.inner, node, "number"));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const Span<const StateTreePropertyReference> references = templ->PropertyReferences();
    REQUIRE(references.Size() == 3);

    const StateTreeIndex16 global =
        DefaultsOf<PropertyRefSourceData>(*templ, tree.sourceTask).chain.index;
    const StateTreeIndex16 writer = DefaultsOf<PropertyRefData>(*templ, node).count.index;
    // 여러 형식을 받는 노드 ref는 그 가운데 하나를 가리키는 매개변수의 ref를 받는다.
    CHECK(DefaultsOf<PropertyRefData>(*templ, node).number.index == writer);
    const StateTreeIndex16 linked = ReferenceOf(*templ, "Call").index;
    REQUIRE(global.IsValid() && writer.IsValid() && linked.IsValid());
    CHECK(global != writer && global != linked && writer != linked);
    CHECK(ReferenceOf(*templ, "Root").index == global);
    CHECK(ReferenceOf(*templ, "B").index == global);
    CHECK(ReferenceOf(*templ, "X").index == writer);
    CHECK(!references[global.value].indirect);
    CHECK(references[writer.value].indirect && references[linked.value].indirect);
    CHECK(references[writer.value].sourceHandle.source ==
          StateTreeDataSourceType::SubtreeParameterData);
    CHECK(references[linked.value].sourceHandle.source ==
          StateTreeDataSourceType::StateParameterData);
}

// 연결 상태와 일반 상태의 ref는 Optional이 아니면 묶여야 한다. Subtree의 것은 부르는 쪽이 채우므로
// 보지 않는다.
TEST(StateTreeParameterRef_CompileRequired) {
    for (const bool optional : {false, true}) {
        const StateTreeParameterRef reference = optional
                                                    ? StateTreeParameterRef::ToOptional<int32>()
                                                    : StateTreeParameterRef::To<int32>();
        const uint32 expected = optional ? 0 : 1;
        for (const bool linked : {false, true}) {
            TreeLogs logs(LogLevel::Warning);
            LogInstallScope installed(logs.logs);
            ReferenceTree tree(reference);
            REQUIRE(tree.ready);
            if (!linked) {
                REQUIRE(tree.Point(tree.globals, BagValue(), tree.own));
                REQUIRE(AddReference(tree, tree.b, reference) != Guid{});
            }

            CHECK((tree.Build().Get() != nullptr) == optional);
            CHECK(logs.Count(LogLevel::Error, ReferenceExpectedTemplate) == expected);
        }
    }

    // 묶이지 않은 선택 노드 ref를 소스로 하면 선택 매개변수 ref도 묶이지 않은 채다.
    ReferenceTree tree(StateTreeParameterRef::ToOptional<int32>());
    REQUIRE(tree.ready);
    REQUIRE(tree.Point(tree.sourceTask, tree.SourceField("chain"), tree.own));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->PropertyReferences().IsEmpty() && !ReferenceOf(*templ, "Call").index.IsValid());
}

// ref의 형식은 Subtree가 정한다. 연결 상태의 override는 알리지 않고 건너뛴다.
TEST(StateTreeParameterRef_CompileOverride) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const Guid own = AddReference(tree, tree.call, StateTreeParameterRef::ToOptional<float>());
    REQUIRE(own != Guid{} && Override(tree, tree.call, ValueId));
    REQUIRE(tree.Point(tree.globals, BagValue(), own));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(ReferenceOf(*templ, "Call").valueType == StateTreeRefValueType::Int32);
    CHECK(!ReferenceOf(*templ, "Call").optional);
    CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
}

// ref를 담은 struct를 override하면 ref의 형식까지 바뀌므로 Warning 뒤 Subtree의 값을 쓴다.
TEST(StateTreeParameterRef_CompileOverrideHolder) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    LinkedTree tree;
    REQUIRE(tree.ready);
    const ParameterRefNodeData defaults;
    ParameterRefNodeData other;
    other.reference = StateTreeParameterRef::ToOptional<float>();
    REQUIRE(AddHolder(tree, tree.sub, defaults) != Guid{});
    REQUIRE(AddHolder(tree, tree.call, other) != Guid{});
    REQUIRE(Override(tree, tree.call, ValueId));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(logs.Count(LogLevel::Warning, ParameterOverrideReferenceTemplate) == 1);
    const auto* held = static_cast<const ParameterRefNodeData*>(
        ValueIn(*templ, "Call", GeneratedType<ParameterRefNodeData>::Id()));
    CHECK(held->reference.valueType == StateTreeRefValueType::Int32);
}

// 노드에 둔 매개변수 ref는 노드의 property ref처럼 번호를 나눈다. 매개변수의 ref를 소스로 하면
// 간접 참조다.
TEST(StateTreeParameterRef_CompileInNodes) {
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const ParameterRefNodeData held;
    const Guid first = AddRefTask(tree, tree.root, "First", held);
    const Guid second = AddRefTask(tree, tree.root, "Second", held);
    const Guid native = AddRefTask(tree, tree.root, "Native", tree.target);
    const Guid indirect = AddRefTask(tree, tree.sub, "Indirect", held);
    REQUIRE(first != Guid{} && second != Guid{} && native != Guid{} && indirect != Guid{});
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment reference[] = {HeldReference(tree)};
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefData>(tree, "count")};
    REQUIRE(BindPath(tree, tree.globals, Segments(bag), first, Segments(reference)));
    REQUIRE(BindPath(tree, first, Segments(reference), second, Segments(reference)));
    REQUIRE(BindPath(tree, second, Segments(reference), native, Segments(count)));
    REQUIRE(tree.Point(second, reference[0], tree.own));
    REQUIRE(BindPath(tree, tree.inner, Segments(bag), indirect, Segments(reference)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const auto indexOf = [&templ](const Guid& node) noexcept {
        return DefaultsOf<ParameterRefNodeData>(*templ, node).reference.index;
    };
    const StateTreeIndex16 global = indexOf(first);
    REQUIRE(global.IsValid() && indexOf(indirect).IsValid());
    CHECK(indexOf(second) == global && ReferenceOf(*templ, "Call").index == global);
    CHECK(DefaultsOf<PropertyRefData>(*templ, native).count.index == global);
    CHECK(templ->PropertyReferences().Size() == 2);
    CHECK(!templ->PropertyReferences()[global.value].indirect);
    CHECK(templ->PropertyReferences()[indexOf(indirect).value].indirect);
}

// 그 밖의 오류: 노드의 ref와 다른 형식, 묶지 않은 노드의 필수 ref, 보통 복사, 출력, 형식 없는
// ref, 노드 ref와 다른 형식, 여러 형식을 받는 노드 ref를 소스로 하는 ref.
TEST(StateTreeParameterRef_CompileErrors) {
    enum class Case : uint8 {
        NodeOtherType,
        NodeRequired,
        Copy,
        Output,
        NoType,
        OtherType,
        ManyTypes
    };

    struct Row {
        Case item;
        const char* error;
    };

    const Row rows[] = {{Case::NodeOtherType, ReferenceTypeTemplate},
                        {Case::NodeRequired, ReferenceExpectedTemplate},
                        {Case::Copy, IncompatibleTemplate},
                        {Case::Output, OutputToReferenceTemplate},
                        {Case::NoType, ReferenceNoTypeTemplate},
                        {Case::OtherType, ReferenceTypeTemplate},
                        {Case::ManyTypes, ReferenceTypeTemplate}};
    for (const Row& row : rows) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ReferenceTree tree(row.item == Case::NoType ? StateTreeParameterRef{}
                                                    : StateTreeParameterRef::To<int32>());
        REQUIRE(tree.ready);
        ParameterRefNodeData holding;
        if (row.item == Case::NodeOtherType) {
            holding.reference = StateTreeParameterRef::To<float>();
        } else if (row.item == Case::NodeRequired) {
            holding.reference = StateTreeParameterRef::To<int32>();
        }

        const Guid holder = AddRefTask(tree, tree.root, "Holder", holding);
        const Guid node = AddRefTask(tree, tree.x, "Writer", tree.target);
        const Guid output = AddRefTask(tree, tree.x, "Output", tree.source);
        REQUIRE(holder != Guid{} && node != Guid{} && output != Guid{});
        const StateTreeBindingSegment held = FieldSegment<ParameterRefNodeData>(tree, "reference");
        const StateTreeBindingSegment heldPath[] = {held};
        const StateTreeBindingSegment bag[] = {BagValue()};
        const StateTreeBindingSegment result[] = {tree.SourceField("result")};
        if (row.item != Case::ManyTypes) {
            REQUIRE(tree.Point(tree.sourceTask, tree.SourceField("result"), tree.own));
        }

        switch (row.item) {
        case Case::NodeOtherType:
            REQUIRE(BindPath(tree, tree.globals, Segments(bag), holder, Segments(heldPath)));
            break;
        case Case::NodeRequired:
            break;
        case Case::Copy:
            REQUIRE(FeedNode(tree, tree.inner, IdOf<ProbeTask>(tree, tree.xt)));
            break;
        case Case::Output:
            REQUIRE(BindPath(tree, tree.inner, Segments(bag), output, Segments(result)));
            break;
        case Case::NoType:
            break;
        case Case::OtherType:
            REQUIRE(tree.Follow(tree.inner, node, "text"));
            break;
        case Case::ManyTypes: {
            const Guid many = AddRefTask(tree, tree.root, "Many", tree.target);
            const StateTreeBindingSegment number[] = {
                FieldSegment<PropertyRefData>(tree, "number")};
            REQUIRE(BindPath(tree, tree.sourceTask, Segments(result), many, Segments(number)));
            REQUIRE(tree.Point(many, number[0], tree.own));
            break;
        }
        }

        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, row.error) == 1);
    }
}

} // namespace state_tree_parameter_ref_compile_tests_file

} // namespace rocks::test
