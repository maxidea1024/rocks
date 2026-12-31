#include <Core/Move.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeCompiledStaticVariable.h>
#include <Plume/PlumeResolveStaticBool.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

// PU6d2 static bool binding 풀이 시험이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.3절): System.·Emitter.(풀린 이미터 이름)·이미터 이름
// 직접 찾기(대소문자 무시), 쓰지 않음 NotWritten, bool 아님 NotBool, 스크립트끼리 다름 Conflict,
// 입자·User·다른 이미터 이름 UnsupportedNamespace, 빈 binding InvalidArgument.
namespace plume_resolve_static_bool_tests_file {

using namespace rocks;
using plume_hand_test::TestAllocator;

namespace {

void AddStatic(PlumeCompiledSystemData& data, StringView name, PlumeTypeId type, int32 value,
               bool differ = false) {
    PlumeCompiledStaticVariable variable(TestAllocator());
    variable.type = type;
    variable.value = value;
    variable.scriptsDiffer = differ;
    REQUIRE(variable.name.TryAppend(name));
    REQUIRE(data.staticVariables.TryPushBack(Move(variable)));
}

// 이름 순(ASCII 대소문자 무시)으로 기록을 둔 결과다.
void FillStatics(PlumeCompiledSystemData& data) {
    AddStatic(data, "Fire.Conflict", PlumeTypes::Bool, 1, true);
    AddStatic(data, "Fire.On", PlumeTypes::Bool, 1);
    AddStatic(data, "System.Int", PlumeTypes::Int, 0);
    AddStatic(data, "System.Off", PlumeTypes::Bool, 0);
    AddStatic(data, "System.On", PlumeTypes::Bool, 1);
}

// name을 고른 binding을 Particles 소스 렌더러 기준으로 이미터 Fire에서 푼다.
PlumeStaticBoolResolution Resolve(const PlumeCompiledSystemData& data, StringView name,
                                  ErrorCode& error) {
    PlumeAttributeBinding binding(TestAllocator());
    if (auto named = PlumeSetBindingName(binding, name, PlumeRendererSourceMode::Particles, "Fire");
        !named) {
        error = named.Error();
        return PlumeStaticBoolResolution{};
    }

    auto resolved =
        PlumeResolveStaticBool(data, binding, PlumeRendererSourceMode::Particles, "Fire");
    error = resolved ? ErrorCode::None : resolved.Error();
    return resolved ? resolved.Value() : PlumeStaticBoolResolution{};
}

} // namespace

TEST(Plume_ResolveStaticBoolNames) {
    PlumeCompiledSystemData data;
    FillStatics(data);
    ErrorCode error = ErrorCode::None;

    PlumeStaticBoolResolution on = Resolve(data, "System.On", error);
    CHECK(error == ErrorCode::None);
    CHECK(on.status == PlumeStaticBoolStatus::Resolved && on.value);
    PlumeStaticBoolResolution off = Resolve(data, "system.OFF", error);
    CHECK(off.status == PlumeStaticBoolStatus::Resolved && !off.value);

    // Emitter. 별칭과 이미터 이름 직접 쓰기는 같은 기록이다.
    PlumeStaticBoolResolution alias = Resolve(data, "Emitter.On", error);
    CHECK(alias.status == PlumeStaticBoolStatus::Resolved && alias.value);
    PlumeStaticBoolResolution direct = Resolve(data, "Fire.On", error);
    CHECK(direct.status == PlumeStaticBoolStatus::Resolved && direct.value);
}

TEST(Plume_ResolveStaticBoolStatuses) {
    PlumeCompiledSystemData data;
    FillStatics(data);
    ErrorCode error = ErrorCode::None;

    CHECK(Resolve(data, "System.Missing", error).status == PlumeStaticBoolStatus::NotWritten);
    CHECK(Resolve(data, "System.Int", error).status == PlumeStaticBoolStatus::NotBool);
    PlumeStaticBoolResolution conflict = Resolve(data, "Emitter.Conflict", error);
    CHECK(conflict.status == PlumeStaticBoolStatus::Conflict && !conflict.value);

    // 입자(암시·명시)·User·다른 이미터는 풀지 않는다.
    CHECK(Resolve(data, "On", error).status == PlumeStaticBoolStatus::UnsupportedNamespace);
    CHECK(Resolve(data, "Particles.On", error).status ==
          PlumeStaticBoolStatus::UnsupportedNamespace);
    CHECK(Resolve(data, "User.On", error).status == PlumeStaticBoolStatus::UnsupportedNamespace);
    CHECK(Resolve(data, "Smoke.On", error).status == PlumeStaticBoolStatus::UnsupportedNamespace);
    CHECK(error == ErrorCode::None);

    // 빈 binding은 호출자 계약 위반이다.
    PlumeAttributeBinding empty(TestAllocator());
    CHECK(PlumeResolveStaticBool(data, empty, PlumeRendererSourceMode::Particles, "Fire").Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace plume_resolve_static_bool_tests_file
