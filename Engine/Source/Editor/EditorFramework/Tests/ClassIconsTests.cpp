#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/World.h>

// 클래스 아이콘 표 시험이다: 레벨 스크립트는 Actor가 아니라 제 그림이다(Docs/Design/LevelScript
// 11.10절). 표에 없는 파생이 부모의 그림을 쓰는 것은 AudioPlacement 시험이 본다.
using namespace rocks;

namespace class_icons_tests_file {

using editor::ClassIcons;

TEST(ClassIcons_LevelScriptHasItsOwnIcon) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules).IsOk());
    auto script = ClassIcons::NameOf(types, ObjectTypeIdOf<LevelScript>());
    auto actor = ClassIcons::NameOf(types, ObjectTypeIdOf<Actor>());
    REQUIRE(script && actor);
    CHECK(script.Value() == StringView("LevelScript") && actor.Value() == StringView("Actor"));
    CHECK(ClassIcons::KeyOf(script.Value()) ==
          ui::VectorImageKey::FromPath("ClassIcons/LevelScript"));
    CHECK(modules.Unregister().IsOk());
}

} // namespace class_icons_tests_file
