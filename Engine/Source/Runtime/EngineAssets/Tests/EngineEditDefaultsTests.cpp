#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <ObjectSerialization/EditDefaults.h>
#include <TestSupport/Test.h>

// 엔진 타입 전부의 편집 기본값 범위 검사다(Docs/Design/EditorMetadata 4.4절 — CU1e1): 엔진 묶음
// 모듈이 등록한 클래스·struct의 기본값이 강제 범위(Min·Max) 안이다. 엔진 필드 이관(CU1f)에서 범위를
// 붙인 모듈의 실수를 잡는다.
using namespace rocks;
namespace engine_edit_defaults_tests_file {

#if ROCKS_WITH_EDITOR_DATA
inline constexpr LogCategory LogEditDefaultsTest{"Test.EditDefaults"};

TEST(Engine_EditDefaultsAreWithinEditRanges) {
    SystemAllocator allocator;
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        Engine engine(allocator);
        REQUIRE(engine.Initialize(config));
        {
            Array<EditDefaultViolation> violations(allocator);
            ObjectRegistry& objects = engine.Objects();
            const ObjectAccessContext access = objects.OwnerAccess();
            REQUIRE(CheckEditDefaults(objects, access, allocator, violations));
            // 위반마다 타입·첫 필드·원인을 남긴다(어느 기본값인지 찾게).
            for (const EditDefaultViolation& violation : violations) {
                Log::Error(LogEditDefaultsTest,
                           "Default outside the edit range: type {Type} field {Field} ({Reason})",
                           violation.type,
                           violation.steps != 0 ? violation.path[0].fieldId : Guid{},
                           StringView(ErrorCodeName(violation.error)));
            }

            CHECK(violations.Size() == 0);
        }

        REQUIRE(engine.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
#endif

} // namespace engine_edit_defaults_tests_file
