#include <AssetRuntime/PerPlatformBool.generated.h>
#include <AssetRuntime/PerPlatformBool.h>
#include <AssetRuntime/PerPlatformFloat.generated.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetRuntime/PerPlatformInt32.generated.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <AssetRuntime/PerPlatformResolver.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>

// 대상 프로파일별 값 시험이다(Docs/Design/MeshAnimationAssets 5.5.1절 2): 덮어쓰기 표에 있으면 그
// 값, 없거나 None이면 기본값, 키는 Name 비교 규칙(ASCII 대소문자 무시).
using namespace rocks;
namespace per_platform_value_tests_file {

TEST(PerPlatform_ResolveUsesOverrideOrDefault) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    const Name android = names.TryIntern("Android").Value();
    const Name windows = names.TryIntern("Windows").Value();
    PerPlatformFloat size(allocator);
    CHECK(size.defaultValue == 0.0f && size.Resolve(android) == 0.0f);
    size.defaultValue = 1.0f;
    REQUIRE(size.perPlatform.Insert(android, 0.25f));
    CHECK(size.Resolve(android) == 0.25f);
    CHECK(size.Resolve(windows) == 1.0f);
    CHECK(size.Resolve(Name{}) == 1.0f);
    CHECK(size.Resolve(names.TryIntern("ANDROID").Value()) == 0.25f);

    PerPlatformInt32 lod(allocator);
    CHECK(lod.defaultValue == 0);
    lod.defaultValue = -1;
    REQUIRE(lod.perPlatform.Insert(windows, 3));
    CHECK(lod.Resolve(windows) == 3 && lod.Resolve(android) == -1 && lod.Resolve(Name{}) == -1);
}

// PerPlatformBool(UE FPerPlatformBool — 기본 거짓, 맵 EditorOnly): 기본값, 덮어쓰기, None 프로파일.
TEST(PerPlatform_BoolResolves) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    PerPlatformBool value(allocator);
    const Name android = names.TryIntern("Android").Value();
    CHECK(!value.defaultValue && !value.Resolve(android));
    REQUIRE(value.perPlatform.Insert(android, true));
    CHECK(value.Resolve(android) && !value.Resolve(names.TryIntern("Windows").Value()) &&
          !value.Resolve(Name{}));
    value.perPlatform.Clear();
    CHECK(names.Shutdown());
}

// 쿠킹의 풀기(Docs/Design/VirtualTexture 5.4절 1): 세 타입은 대상 프로파일의 값만 가진 사본이
// 되고, 원래 값과 다른 타입은 그대로다. 프로파일이 없으면 아무것도 바꾸지 않는다. pool에 없는
// 이름이면 덮어쓴 값이 없는 것이라 기본값만 남는다.
TEST(PerPlatform_ResolverSubstitutes) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    {
        const Name windows = names.TryIntern("Windows").Value();
        const Name android = names.TryIntern("Android").Value();
        PerPlatformFloat number(allocator);
        number.defaultValue = 1.0f;
        REQUIRE(number.perPlatform.Insert(windows, 0.5f) &&
                number.perPlatform.Insert(android, 0.25f));
        PerPlatformInt32 integer(allocator);
        integer.defaultValue = 4;
        REQUIRE(integer.perPlatform.Insert(windows, 7));
        PerPlatformBool boolean(allocator);
        REQUIRE(boolean.perPlatform.Insert(windows, true));
        const TypeId numberType = GeneratedType<PerPlatformFloat>::Id();
        const TypeId integerType = GeneratedType<PerPlatformInt32>::Id();
        const TypeId booleanType = GeneratedType<PerPlatformBool>::Id();
        CHECK(IsPerPlatformType(numberType) && IsPerPlatformType(integerType) &&
              IsPerPlatformType(booleanType) && !IsPerPlatformType(TypeId{}));

        PerPlatformResolver resolver(allocator);
        CHECK(resolver.Substitute(numberType, &number) == &number);
        REQUIRE(resolver.Begin(&names, "windows"));
        const auto* solved =
            static_cast<const PerPlatformFloat*>(resolver.Substitute(numberType, &number));
        REQUIRE(solved != &number);
        CHECK(solved->defaultValue == 0.5f && solved->perPlatform.IsEmpty());
        CHECK(number.defaultValue == 1.0f && number.perPlatform.Count() == 2);
        CHECK(static_cast<const PerPlatformInt32*>(resolver.Substitute(integerType, &integer))
                  ->defaultValue == 7);
        CHECK(static_cast<const PerPlatformBool*>(resolver.Substitute(booleanType, &boolean))
                  ->defaultValue);
        CHECK(resolver.Substitute(TypeId{}, &number) == &number);

        REQUIRE(resolver.Begin(&names, "NeverInterned"));
        solved = static_cast<const PerPlatformFloat*>(resolver.Substitute(numberType, &number));
        CHECK(solved != &number && solved->defaultValue == 1.0f && solved->perPlatform.IsEmpty());
        REQUIRE(resolver.Begin(nullptr, "Windows"));
        solved = static_cast<const PerPlatformFloat*>(resolver.Substitute(numberType, &number));
        CHECK(solved->defaultValue == 1.0f);
        REQUIRE(resolver.Begin(&names, StringView()));
        CHECK(resolver.Substitute(numberType, &number) == &number);
    }

    CHECK(names.Shutdown());
}

// 필드 ID: 세 타입은 두 필드가 모두 있고 서로 다르다. 다른 타입은 0이다.
TEST(PerPlatform_FieldIds) {
    for (const TypeId type :
         {GeneratedType<PerPlatformBool>::Id(), GeneratedType<PerPlatformFloat>::Id(),
          GeneratedType<PerPlatformInt32>::Id()}) {
        const PerPlatformFields fields = PerPlatformFieldsOf(type);
        CHECK(fields.defaultValue != Guid{} && fields.perPlatform != Guid{});
        CHECK(fields.defaultValue != fields.perPlatform);
    }

    CHECK(PerPlatformFieldsOf(TypeId{}).defaultValue == Guid{});
}

} // namespace per_platform_value_tests_file
