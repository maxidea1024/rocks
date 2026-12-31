#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/EditDefaults.h>
#include <TestSupport/Test.h>

// 편집 기본값 범위 검사 시험이다(Docs/Design/EditorMetadata 4.4절 — CU1e1): 시험 fixture 모듈
// 전체에서 일부러 범위 밖으로 둔 기본값만 위반으로 나오고(클래스 레코드·숫자 struct 바깥
// 범위·ReadOnly·끝 빼기·struct 기본 생성 값·Registry 컨테이너를 담은 struct), 나머지 타입은 위반이
// 없다.
using namespace rocks;
namespace edit_defaults_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using reflection_fixture::EditorMetaEntry;
using reflection_fixture::EditorMetaOutOfRange;
using reflection_fixture::EditorMetaOutOfRangeEntry;
using reflection_fixture::EditorMetaReferenceEntry;

Guid FieldIdOf(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

bool Has(const Array<EditDefaultViolation>& violations, TypeId type, Guid first,
         Guid second = Guid{}) noexcept {
    for (const EditDefaultViolation& violation : violations) {
        const bool path = violation.steps == (second == Guid{} ? 1u : 2u) &&
                          violation.path[0].fieldId == first &&
                          (second == Guid{} || violation.path[1].fieldId == second);
        if (violation.type == type && path && violation.error == ErrorCode::None) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(EditDefaults_ReportsOnlyOutOfRangeDefaults) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        ModuleRegistration registration(types, allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        ObjectRegistry registry(allocator, types, {0x45444654, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        Array<EditDefaultViolation> violations(allocator);
        REQUIRE(CheckEditDefaults(registry, access, allocator, violations));

        const TypeSchema& holder = GeneratedType<EditorMetaOutOfRange>::Schema();
        const TypeId holderId = GeneratedType<EditorMetaOutOfRange>::Id();
        CHECK(Has(violations, holderId, FieldIdOf(holder, "count")));
        CHECK(Has(violations, holderId, FieldIdOf(holder, "scale")));
        CHECK(Has(violations, holderId, FieldIdOf(holder, "locked")));
        CHECK(Has(violations, holderId, FieldIdOf(holder, "entry"),
                  FieldIdOf(GeneratedType<EditorMetaEntry>::Schema(), "weight")));
        const TypeId entryId = GeneratedType<EditorMetaOutOfRangeEntry>::Id();
        const Guid entryLevel =
            FieldIdOf(GeneratedType<EditorMetaOutOfRangeEntry>::Schema(), "level");
        CHECK(Has(violations, entryId, entryLevel));

        // Registry 컨테이너를 담은 struct도 읽는다(자기 멤버와 안쪽 struct 멤버).
        static_assert(GeneratedType<EditorMetaReferenceEntry>::ContainsReferenceArray);
        const TypeSchema& reference = GeneratedType<EditorMetaReferenceEntry>::Schema();
        const TypeId referenceId = GeneratedType<EditorMetaReferenceEntry>::Id();
        CHECK(Has(violations, referenceId, FieldIdOf(reference, "level")));
        CHECK(Has(violations, referenceId, FieldIdOf(reference, "entry"), entryLevel));

        // 위반은 정확히 이 일곱이다(범위 안 필드·다른 fixture 타입은 없다, 읽기 오류도 없다).
        CHECK(violations.Size() == 7);
        for (const EditDefaultViolation& violation : violations) {
            CHECK(violation.error == ErrorCode::None);
            CHECK(violation.type == holderId || violation.type == entryId ||
                  violation.type == referenceId);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
#endif

} // namespace edit_defaults_tests_file
