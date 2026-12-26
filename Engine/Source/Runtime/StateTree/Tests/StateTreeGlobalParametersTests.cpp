#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeGlobalParameters.h>

// 시작하는 쪽이 줄 전역 매개변수를 만드는 시험이다(Docs/Design/StateTree 12.7절, SR6c): 고른 값과
// 기본값, 맞지 않는 서술, property ref, 할당 실패.
namespace rocks::test {

namespace state_tree_global_parameters_tests_file {

namespace {

using namespace state_tree_parameter_ref_test;
using state_tree_parameter_test::BagField;
using state_tree_parameter_test::MakeValueBag;
using state_tree_parameter_test::ValueOf;

constexpr int32 AssetValue = 5;
constexpr int32 AssetSpeed = 7;
constexpr int32 GivenValue = 30;
constexpr int32 GivenSpeed = 70;
constexpr StringView SpeedName = "Speed";
constexpr StringView TextName = "Text";
constexpr StringView LongText = "a parameter text that is longer than any inline string buffer";

constexpr const char* MismatchWarning =
    "State Tree ({Asset}) parameter {Id} does not match the given parameters. The default value is "
    "used";
constexpr const char* ReferenceWarning =
    "State Tree ({Asset}) parameter {Id} holds a property reference and can't be overridden";

bool MakePairBag(ExecScene& exec, int32 value, int32 speed, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Speed", PropertyBagPropertyType::Int32}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetInt64(ValueName, value).IsOk() && out.SetInt64(SpeedName, speed).IsOk();
}

bool MakeTextBag(ExecScene& exec, StringView text, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Text", PropertyBagPropertyType::String}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetString(TextName, text).IsOk();
}

// 기본값이 defaults인 에셋의 template이다.
SharedPtr<const StateTreeTemplate> BuildWith(ExecScene& exec, PropertyBag defaults) noexcept {
    StateTree* const tree = exec.Get<StateTree>(exec.tree);
    const ObjectHandle root = exec.Root("Root");
    if (tree == nullptr || root.IsNull() || exec.Task(root, "T").IsNull()) {
        return {};
    }

    tree->parameters = Move(defaults);
    tree->parametersId = exec.scene.NextId();
    return exec.Build();
}

Result<PropertyBag> Made(ExecScene& exec, const StateTreeTemplate& templ, const PropertyBag& values,
                         Span<const Guid> overrides) noexcept {
    return MakeStateTreeGlobalParameters(exec.scene.registry.Types(), templ, values, overrides,
                                         exec.scene.env.allocator);
}

} // namespace

TEST(StateTreeGlobalParameters_TakesOnlyTheChosenValues) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    PropertyBag defaults;
    PropertyBag given;
    REQUIRE(exec.scene.registered && MakePairBag(exec, AssetValue, AssetSpeed, defaults) &&
            MakePairBag(exec, GivenValue, GivenSpeed, given));
    const SharedPtr<const StateTreeTemplate> templ = BuildWith(exec, Move(defaults));
    REQUIRE(templ.Get() != nullptr);
    const Guid chosen[] = {BagField(0)};
    auto made = Made(exec, *templ, given, chosen);
    REQUIRE(made);
    CHECK(ValueOf(made.Value()) == GivenValue);
    CHECK(made.Value().GetInt64(SpeedName).Value() == AssetSpeed);
    // 준 묶음은 그대로다.
    CHECK(given.GetInt64(SpeedName).Value() == GivenSpeed);

    auto none = Made(exec, *templ, given, {});
    REQUIRE(none);
    CHECK(ValueOf(none.Value()) == AssetValue);
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 0);
}

// 준 묶음에 없는 id, 에셋에 없는 서술, 종류가 다른 서술은 저마다 Warning 뒤 기본값이다.
TEST(StateTreeGlobalParameters_SkipsMismatches) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    PropertyBag defaults;
    PropertyBag pair;
    PropertyBag text;
    PropertyBag value;
    REQUIRE(exec.scene.registered && MakeValueBag(exec, AssetValue, defaults) &&
            MakePairBag(exec, GivenValue, GivenSpeed, pair) && MakeTextBag(exec, LongText, text) &&
            MakeValueBag(exec, GivenValue, value));
    const SharedPtr<const StateTreeTemplate> templ = BuildWith(exec, Move(defaults));
    REQUIRE(templ.Get() != nullptr);

    const Guid both[] = {BagField(0), BagField(1)};
    auto absent = Made(exec, *templ, value, both);
    REQUIRE(absent);
    CHECK(ValueOf(absent.Value()) == GivenValue);
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 1);

    auto unknown = Made(exec, *templ, pair, both);
    REQUIRE(unknown);
    CHECK(ValueOf(unknown.Value()) == GivenValue);
    CHECK(!unknown.Value().GetInt64(SpeedName));
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 2);

    const Guid first[] = {BagField(0)};
    auto other = Made(exec, *templ, text, first);
    REQUIRE(other);
    CHECK(ValueOf(other.Value()) == AssetValue);
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 3);
}

// property ref와 그것을 담은 struct는 바인딩만 정할 수 있다.
TEST(StateTreeGlobalParameters_RefusesReferences) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    const TypeId holderType = GeneratedType<ParameterRefNodeData>::Id();
    const BagMember holderMembers[] = {{"Value", PropertyBagPropertyType::Struct, holderType}};
    PropertyBag defaults;
    PropertyBag reference;
    PropertyBag holder;
    REQUIRE(exec.scene.registered && MakeValueBag(exec, AssetValue, defaults) &&
            MakeReferenceBag(exec, StateTreeParameterRef::To<int32>(), reference) &&
            MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, holderMembers, holder));
    const SharedPtr<const StateTreeTemplate> templ = BuildWith(exec, Move(defaults));
    REQUIRE(templ.Get() != nullptr);
    const Guid chosen[] = {BagField(0)};
    uint32 refused = 0;
    for (const PropertyBag* const values : {&reference, &holder}) {
        auto made = Made(exec, *templ, *values, chosen);
        REQUIRE(made);
        CHECK(ValueOf(made.Value()) == AssetValue);
        ++refused;
        CHECK(logs.Count(LogLevel::Warning, ReferenceWarning) == refused);
    }

    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 0);
}

// 어느 할당이 실패해도 OutOfMemory이고 새는 것이 없다.
TEST(StateTreeGlobalParameters_AllocationFailure) {
    ExecScene exec(1);
    PropertyBag defaults;
    PropertyBag given;
    REQUIRE(exec.scene.registered && MakeTextBag(exec, LongText, defaults) &&
            MakeTextBag(exec, LongText, given));
    const SharedPtr<const StateTreeTemplate> templ = BuildWith(exec, Move(defaults));
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator live(exec.scene.env.allocator);
    const Guid chosen[] = {BagField(0)};
    const auto make = [&]() noexcept {
        return MakeStateTreeGlobalParameters(exec.scene.registry.Types(), *templ, given, chosen,
                                             live)
            .Error();
    };
    live.FailFrom(0);
    REQUIRE(make() == ErrorCode::None);
    const uint64 needed = live.attempts;
    REQUIRE(needed > 0 && live.live == 0);
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        live.FailFrom(attempt);
        CHECK(make() == ErrorCode::OutOfMemory);
        CHECK(live.live == 0);
    }
}

} // namespace state_tree_global_parameters_tests_file

} // namespace rocks::test
