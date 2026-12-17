#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorRegistration.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>

#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 머티리얼 편집기 등록 시험이다(Docs/Design/MaterialEditor 5.8절 ME1c1·5.10절): Material 종류·
// 편집기·저장 전 hook을 올리고, 두 번이면 AlreadyExists, 셸 표 줄과 같은 종류가 이미 있으면 종류
// 등록이 AlreadyExists다. 놓으면 모두 빠진다.
namespace material_editor_registration_tests_file {

using namespace rocks;
using editor::AssetKindRegistry;
using editor::EditorCommands;
using editor::MaterialEditorRegistration;
using editor::ShellExtensions;

TEST(MaterialEditor_RegistersKindEditorAndPreSave) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    EditorCommands commands(allocator);
    const TypeId material = ObjectTypeIdOf<Material>();

    MaterialEditorRegistration registration(allocator);
    REQUIRE(registration.Register({.extensions = extensions, .kinds = kinds, .commands = commands},
                                  {}));
    CHECK(registration.IsRegistered());
    const editor::AssetKindDesc* kind = kinds.FindExact(material);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Material");
    CHECK(!kind->open.IsBound());
    CHECK(extensions.AssetEditorName(material) == editor::MaterialEditorName);
    REQUIRE(extensions.AssetEditorDisplayName(material) != nullptr);
    CHECK(extensions.AssetEditorDisplayName(material)->SourcePattern() == "Material Editor");
    // 저장 전 참조 맞춤 hook이 Material 형에 걸린다.
    CHECK(extensions.AssetPreSave().Find(material) != nullptr);
    // 편집기 catalog는 첫 창을 열 때 만든다.
    CHECK(registration.Catalog() == nullptr);

    // 두 번이면 AlreadyExists, 다른 등록도 같은 종류를 올리지 못한다(셸 표 줄이 남아 있던 경우).
    CHECK(
        registration.Register({.extensions = extensions, .kinds = kinds, .commands = commands}, {})
            .Error() == ErrorCode::AlreadyExists);
    MaterialEditorRegistration other(allocator);
    CHECK(other.Register({.extensions = extensions, .kinds = kinds, .commands = commands}, {})
              .Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());

    registration.Release();
    CHECK(!registration.IsRegistered());
    CHECK(kinds.FindExact(material) == nullptr);
    CHECK(extensions.AssetEditorName(material).IsEmpty());
    CHECK(extensions.AssetPreSave().Find(material) == nullptr);

    // 놓은 뒤 다른 등록이 올릴 수 있다(앞 등록이 남기지 않았다).
    REQUIRE(other.Register({.extensions = extensions, .kinds = kinds, .commands = commands}, {}));
    other.Release();
}

} // namespace material_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
