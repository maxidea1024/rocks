#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <TestSupport/Test.h>

// 이름으로 enum 찾기(TypeRegistry::AcquireEnumByName — 스크립트 디버거의 값 표기)와 namespace 없는
// 이름(ShortTypeName) 시험이다.
using namespace rocks;
namespace type_registry_enum_name_tests_file {

namespace {

Span<const char> Characters(StringView name) noexcept {
    return Span<const char>(name.Data(), name.ByteCount());
}

} // namespace

TEST(TypeRegistry_FindsEnumsByName) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        auto quality = types.AcquireEnumByName(Characters("TextQuality"));
        REQUIRE(quality);
        CHECK(quality.Value().Kind() == TypeKind::Enum);
        CHECK(quality.Value().Enum().values.Size() == 3);
    }

    // struct와 클래스의 이름은 enum이 아니다.
    CHECK(types.AcquireEnumByName(Characters("TextPoint")).Error() == ErrorCode::NotFound);
    CHECK(types.AcquireEnumByName(Characters("textquality")).Error() == ErrorCode::NotFound);
    CHECK(types.AcquireEnumByName({}).Error() == ErrorCode::InvalidArgument);
    CHECK(registration.Unregister());
    CHECK(types.AcquireEnumByName(Characters("TextQuality")).Error() == ErrorCode::NotFound);
    CHECK(types.Shutdown());
    CHECK(types.AcquireEnumByName(Characters("TextQuality")).Error() == ErrorCode::ShuttingDown);
}

TEST(TypeRegistry_ShortTypeName) {
    CHECK(ShortTypeName("rocks::game::Hero") == "Hero");
    CHECK(ShortTypeName("Hero") == "Hero");
    CHECK(ShortTypeName("").IsEmpty());
}

} // namespace type_registry_enum_name_tests_file
