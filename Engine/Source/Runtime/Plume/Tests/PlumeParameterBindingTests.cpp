#include <Plume/PlumeParameterBindings.h>
#include <Platform/Memory.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

// PU7a 매개변수 binding 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.4절·10.14.9절): 빈 이름, "Emitter." 풀이(대소문자·이미터 이름 바꾸기), User·System·static
// 이름 그대로, "Particles." 거절, 값 binding 타입 검사(PUD218).
namespace plume_parameter_binding_tests_file {

using namespace rocks;
using plume_hand_test::TestAllocator;

namespace {

// binding 이름 name을 emitter로 푼 결과다(오류면 error에).
String ResolveName(StringView name, StringView emitter, bool& bound, ErrorCode& error) {
    PlumeParameterBinding binding(TestAllocator(), name, "StaticMesh");
    PlumeResolvedParameterBinding resolved(TestAllocator());
    error = ErrorCode::None;
    if (auto made = PlumeResolveParameterBinding(binding, emitter, resolved); !made) {
        error = made.Error();
    }

    bound = resolved.bound;
    return Move(resolved.name);
}

} // namespace

TEST(Plume_ParameterBindingResolve) {
    bool bound = true;
    ErrorCode error = ErrorCode::None;
    CHECK(ResolveName("", "Fire", bound, error).IsEmpty());
    CHECK(!bound && error == ErrorCode::None);

    CHECK(ResolveName("Emitter.Mesh", "Fire", bound, error).View() == "Fire.Mesh");
    CHECK(bound);
    CHECK(ResolveName("emitter.Mesh", "Fire", bound, error).View() == "Fire.Mesh");
    // 이미터 이름이 바뀌면 같은 binding이 새 이름으로 풀린다(PUD217).
    CHECK(ResolveName("Emitter.Mesh", "Smoke", bound, error).View() == "Smoke.Mesh");
    // "Emitter" 자체나 점이 없는 이름은 이름공간이 아니다.
    CHECK(ResolveName("EmitterMesh", "Fire", bound, error).View() == "EmitterMesh");

    CHECK(ResolveName("User.Mesh", "Fire", bound, error).View() == "User.Mesh");
    CHECK(ResolveName("System.Mesh", "Fire", bound, error).View() == "System.Mesh");
    CHECK(ResolveName("Smoke.Mesh", "Fire", bound, error).View() == "Smoke.Mesh");
    CHECK(ResolveName("StaticLod", "Fire", bound, error).View() == "StaticLod");
    CHECK(bound && error == ErrorCode::None);

    // 입자 이름은 받지 않는다(UE NotParticle).
    CHECK(ResolveName("Particles.Mesh", "Fire", bound, error).IsEmpty());
    CHECK(error == ErrorCode::InvalidArgument && !bound);
    (void)ResolveName("PARTICLES.Mesh", "Fire", bound, error);
    CHECK(error == ErrorCode::InvalidArgument);
}

TEST(Plume_ParameterBindingValues) {
    // int 기본값: 0의 네 byte.
    PlumeParameterBindingWithValue lod(TestAllocator(), "int");
    CHECK(lod.binding.name.IsEmpty() && lod.binding.type.View() == "int");
    REQUIRE(lod.value.Size() == sizeof(int32));
    auto zero = PlumeReadBindingInt(lod);
    REQUIRE(zero);
    CHECK(zero.Value() == 0);
    REQUIRE(PlumeSetBindingInt(lod, -3));
    auto negative = PlumeReadBindingInt(lod);
    REQUIRE(negative);
    CHECK(negative.Value() == -3);

    // float·vec2·vec3 값도 타입 크기로 담는다(PU14 분석 이미터 쓰임).
    const struct {
        StringView type;
        usize bytes;
    } kinds[] = {
        {"float", sizeof(float)}, {"vec2", 2 * sizeof(float)}, {"vec3", 3 * sizeof(float)}};
    for (const auto& kind : kinds) {
        PlumeParameterBindingWithValue value(TestAllocator(), kind.type);
        CHECK(value.value.Size() == kind.bytes);
        auto bytes = PlumeBindingValueBytes(value, kind.type);
        REQUIRE(bytes);
        CHECK(bytes.Value().Size() == kind.bytes);
        // 다른 타입으로 읽으면 InvalidArgument다.
        auto asInt = PlumeReadBindingInt(value);
        REQUIRE(!asInt);
        CHECK(asInt.Error() == ErrorCode::InvalidArgument);
    }

    // float 값은 byte로 쓰고 같은 byte로 읽는다(타입별 읽기 함수는 쓰는 단계가 더한다 — PU14).
    constexpr float WidthValue = 2.5f;
    PlumeParameterBindingWithValue width(TestAllocator(), "float");
    platform::MemoryCopy(width.value.Data(), &WidthValue, sizeof(float));
    auto widthBytes = PlumeBindingValueBytes(width, "float");
    REQUIRE(widthBytes);
    float widthRead = 0.0f;
    platform::MemoryCopy(&widthRead, widthBytes.Value().Data(), sizeof(float));
    CHECK(widthRead == WidthValue);
    auto wrongType = PlumeBindingValueBytes(width, "vec2");
    REQUIRE(!wrongType);
    CHECK(wrongType.Error() == ErrorCode::InvalidArgument);

    // byte 길이가 타입 크기와 다르면 InvalidArgument, 모르는 타입 이름은 NotFound다.
    PlumeParameterBindingWithValue broken(TestAllocator(), "int");
    REQUIRE(broken.value.TryResize(2));
    auto shortValue = PlumeReadBindingInt(broken);
    REQUIRE(!shortValue);
    CHECK(shortValue.Error() == ErrorCode::InvalidArgument);
    REQUIRE(broken.binding.type.TryAssign("no_such_plume_type"));
    auto unknown = PlumeReadBindingInt(broken);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    REQUIRE(PlumeSetBindingInt(broken, 9));
    auto repaired = PlumeReadBindingInt(broken);
    REQUIRE(repaired);
    CHECK(repaired.Value() == 9 && broken.binding.type.View() == "int");
}

} // namespace plume_parameter_binding_tests_file
