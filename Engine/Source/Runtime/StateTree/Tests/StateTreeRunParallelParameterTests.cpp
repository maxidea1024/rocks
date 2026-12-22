#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>

// 나란히 도는 tree의 매개변수와 override 태그의 시험이다(Docs/Design/StateTree 11.17절, SR5c2).
namespace rocks::test {

namespace state_tree_run_parallel_parameter_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::FeedNode;
using state_tree_parameter_test::MakeValueBag;
using state_tree_parameter_test::ValueName;
using Status = StateTreeRunStatus;

constexpr int32 AssetValue = 2;
constexpr int32 NewValue = 3;
constexpr int32 OwnValue = 10;
constexpr int32 OverrideValue = 30;

constexpr const char* NoDictionaryError =
    "State Tree ({Asset}) needs a tag dictionary to match linked asset overrides ({Code})";
constexpr const char* NoTreeError =
    "State Tree ({Asset}) node ({Node}) can't run a parallel tree: no state tree is set";
constexpr const char* SchemaError =
    "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': it does not have a "
    "compatible schema";
constexpr const char* MismatchWarning =
    "State Tree ({Asset}) node ({Node}) parameter {Id} does not match parallel tree '{Target}'. "
    "The default value is used";

// asset의 전역 Value가 FT의 value가 되고, P가 Value를 OwnValue로 바꾸는 장면이다.
struct ValueTree : ParallelTree {
    explicit ValueTree(bool overridden) noexcept {
        Use(asset);
        const Guid globals = AddGlobals(*this, AssetValue);
        ready = ready && globals != Guid{} && FeedNode(*this, globals, IdOf<ProbeTask>(*this, ft));
        Use(host);
        auto& reference = Get<ParallelTask>(p)->stateTree;
        ready = ready && MakeValueBag(*this, OwnValue, reference.parameters) &&
                (!overridden || reference.parameterOverrides.TryPushBack(ValueId).IsOk());
    }
};

} // namespace

// 바꾼 매개변수만 task의 값이고 나머지는 에셋의 기본값이다.
TEST(StateTreeRunParallelParameter_Values) {
    for (const bool overridden : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ValueTree tree(overridden);
        REQUIRE(tree.ready);
        AssetRun run(tree);
        REQUIRE(run.started);
        CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, overridden ? OwnValue : AssetValue));
        CHECK(run.Stops());
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
    }
}

// 부를 에셋만 다시 컴파일해도 id로 맞춘다. 없어지거나 형식이 바뀐 것은 알리고 기본값을 쓴다.
TEST(StateTreeRunParallelParameter_AssetRebuilt) {
    enum class Case : uint8 {
        NewDefault,
        OtherType,
        Removed
    };

    for (const Case item : {Case::NewDefault, Case::OtherType, Case::Removed}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ValueTree tree(true);
        REQUIRE(tree.ready);
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        REQUIRE(run.ready);
        auto* const data = tree.Get<StateTree>(tree.asset);
        data->bindings.Clear();
        if (item == Case::NewDefault) {
            REQUIRE(data->parameters.SetInt64(ValueName, NewValue));
        } else {
            const BagMember members[] = {{"Value", PropertyBagPropertyType::String}};
            PropertyBag bag;
            REQUIRE(item == Case::Removed ||
                    MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, bag));
            data->parameters = Move(bag);
        }

        const SharedPtr<const StateTreeTemplate> newer = tree.BuildOf(tree.asset);
        REQUIRE(newer.Get() != nullptr && run.data.AddLinkedTemplate(newer) && run.Starts());
        CHECK(tree.log.Count("FT", TestCall::EnterState) == 1);
        const uint32 warnings = item == Case::NewDefault ? 0u : 1u;
        CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == warnings);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == warnings);
        CHECK(run.Stops());
    }
}

// override 태그가 맞는 항목이 있으면 그 에셋과 매개변수를 쓴다. task의 매개변수는 쓰지 않는다.
TEST(StateTreeRunParallelParameter_Override) {
    enum class Case : uint8 {
        NoItem,
        OtherTag,
        SameAsset,
        OtherAsset,
        WithValue,
        NoAsset,
        NoDictionary
    };

    for (const Case item : {Case::NoItem, Case::OtherTag, Case::SameAsset, Case::OtherAsset,
                            Case::WithValue, Case::NoAsset, Case::NoDictionary}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ValueTree tree(true);
        tree.third = tree.scene.Tree(3);
        tree.Use(tree.third);
        const ObjectHandle task = tree.Task(tree.Root("Bow"), "BW");
        tree.Use(tree.host);
        REQUIRE(tree.ready && !task.IsNull());
        tree.Get<ParallelTask>(tree.p)->stateTreeOverrideTag.id = tree.fight;
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        PropertyBag values;
        REQUIRE(run.ready && MakeValueBag(tree, OverrideValue, values));
        StateTreeLinkedOverride entry;
        // 부모 태그도 맞는다.
        entry.stateTag.id = item == Case::OtherTag ? tree.other : tree.mode;
        entry.asset = item == Case::NoAsset      ? ObjectHandle{}
                      : item == Case::OtherAsset ? tree.third
                                                 : tree.asset;
        if (item == Case::WithValue) {
            entry.parameters = &values;
            entry.parameterOverrides = Span<const Guid>(&ValueId, 1);
        }

        REQUIRE(item == Case::NoItem ||
                run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
        StateTreeExecutionContext bare(run.data);
        StateTreeExecutionContext& context = item == Case::NoDictionary ? bare : run.context;
        REQUIRE(context.Start() == Status::Running);
        const bool fails = item == Case::NoAsset || item == Case::NoDictionary;
        CHECK(run.context.LastTickStatus() == (fails ? Status::Failed : Status::Running));
        CHECK(tree.log.Count("BW", TestCall::EnterState) == (item == Case::OtherAsset ? 1u : 0u));
        if (item == Case::NoItem || item == Case::OtherTag) {
            CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, OwnValue));
        } else if (item == Case::SameAsset) {
            CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, AssetValue));
        } else if (item == Case::WithValue) {
            CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, OverrideValue));
        } else {
            CHECK(tree.log.Count("FT", TestCall::EnterState) == 0);
        }

        CHECK(logs.Count(LogLevel::Error, NoTreeError) == (item == Case::NoAsset ? 1u : 0u));
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) ==
              (item == Case::NoDictionary ? 1u : 0u));
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
        CHECK(run.Stops());
    }
}

// 스키마 형식이 같아도 문맥 data 서술이 다르면 부모의 문맥 data를 쓸 수 없다.
TEST(StateTreeRunParallelParameter_OtherContextData) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ParallelTree tree;
    REQUIRE(tree.ready);
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<state_tree_fixture::TestContextValue>::Id(), "Value", tree.scene.NextId(),
         StateTreeExternalDataRequirement::Optional}};
    tree.scene.Schema(tree.asset)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.context.LastTickStatus() == Status::Failed);
    CHECK(logs.Count(LogLevel::Error, SchemaError) == 1);
    CHECK(tree.log.Count("XT", TestCall::EnterState) == 0);
    CHECK(run.Stops());
}

// 스키마가 다른 에셋은 컴파일이 막지만 override로는 올 수 있다.
TEST(StateTreeRunParallelParameter_OtherSchema) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ParallelTree tree;
    tree.third = tree.scene.Tree(3, GeneratedType<state_tree_fixture::TestOtherSchema>::Id());
    tree.Use(tree.third);
    REQUIRE(tree.ready && !tree.Task(tree.Root("Bow"), "BW").IsNull());
    tree.Use(tree.host);
    tree.Get<ParallelTask>(tree.p)->stateTreeOverrideTag.id = tree.fight;
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    StateTreeLinkedOverride entry;
    entry.stateTag.id = tree.fight;
    entry.asset = tree.third;
    REQUIRE(run.ready && run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
    REQUIRE(run.Starts());
    CHECK(run.context.LastTickStatus() == Status::Failed);
    CHECK(logs.Count(LogLevel::Error, SchemaError) == 1);
    CHECK(tree.log.Count("BW", TestCall::EnterState) == 0);
    CHECK(run.Stops());
}

} // namespace state_tree_run_parallel_parameter_tests_file

} // namespace rocks::test
