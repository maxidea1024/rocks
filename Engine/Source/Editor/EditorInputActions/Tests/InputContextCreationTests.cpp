#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/InputContextCreation.h"

#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <InputActions/InputContextCollect.h>
#include <TestSupport/Test.h>

// 고른 액션으로 입력 컨텍스트를 만드는 시험이다(Docs/Design/InputActions 9.3절 — IA6c2).
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetOperationReport;
namespace input_context_creation_tests_file {

namespace {

struct CreationScene {
    explicit CreationScene(AssetEnv& target) noexcept
        : env(target), scene(target, "input-context-create", "input-context-create-engine") {
        ready = input::RegisterInputActionsTypes(env.modules).IsOk() &&
                scene.Prepare(env, nullptr) && scene.Open(env);
    }

    template <class T>
    AssetId Create(StringView path) noexcept {
        AssetOperationReport report(env.allocator);
        return scene.session.CreateAsset(path, TypeIdOf<T>(), {}, report).IsOk() ? report.id
                                                                                 : AssetId{};
    }

    bool Suggests(AssetId action, StringView folder, StringView name) noexcept {
        String foundFolder(env.allocator);
        String foundName(env.allocator);
        return editor::SuggestInputContextPath(scene.session, action, foundFolder, foundName)
                   .IsOk() &&
               foundFolder.View() == folder && foundName.View() == name;
    }

    const input::InputContext* Context(AssetId id) noexcept {
        EditorPackageSet& packages = scene.session.Packages();
        auto opened = packages.Open(id);
        auto asset =
            opened ? packages.Registry().FindChild(packages.Access(), opened.Value(), StringView())
                   : Result<ObjectHandle>::Failure(opened.Error());
        return asset ? Pointer<input::InputContext>(packages.Registry(), asset.Value()) : nullptr;
    }

    bool IsFree(StringView path) noexcept {
        AssetOperationReport report(env.allocator);
        const Result<bool> free = scene.session.IsPathAvailable(path, report);
        return free && free.Value();
    }

    AssetEnv& env;
    SessionScene scene;
    bool ready = false;
};

} // namespace

// 액션의 폴더에 "<이름>Context"이고, 차 있으면 번호가 붙는다. 색인에 없는 액션은 오류다.
TEST(InputContextCreation_SuggestsFreeNameNextToAction) {
    AssetEnv env;
    CreationScene scene(env);
    REQUIRE(scene.ready);
    const AssetId jump = scene.Create<input::InputAction>("/Game/Input/Jump");
    REQUIRE(!jump.IsNull());
    CHECK(scene.Suggests(jump, "/Game/Input", "JumpContext"));

    REQUIRE(!scene.Create<input::InputContext>("/Game/Input/JumpContext").IsNull());
    CHECK(scene.Suggests(jump, "/Game/Input", "JumpContext1"));

    String folder(env.allocator);
    String name(env.allocator);
    CHECK(!editor::SuggestInputContextPath(scene.scene.session, AssetId{{0x45494133, 1}}, folder,
                                           name));
}

// 액션마다 빈 키 매핑 하나가 고른 차례로 들어가고, 되풀이된 액션은 한 번만 들어간다.
TEST(InputContextCreation_AddsOneEmptyMappingPerAction) {
    AssetEnv env;
    CreationScene scene(env);
    REQUIRE(scene.ready);
    const AssetId jump = scene.Create<input::InputAction>("/Game/Jump");
    const AssetId fire = scene.Create<input::InputAction>("/Game/Fire");
    REQUIRE(!jump.IsNull() && !fire.IsNull());

    const AssetId chosen[] = {fire, jump, fire};
    AssetOperationReport report(env.allocator);
    const auto made =
        editor::CreateInputContext(scene.scene.session, "/Game/FireContext", chosen, report);
    REQUIRE(made);
    CHECK(made.Value() == report.id && report.path.View() == "/Game/FireContext");

    // 만들기는 저장한 뒤 닫으므로 저장한 파일에서 다시 읽는다.
    CHECK(scene.scene.session.Packages().Find(made.Value()) == nullptr);
    const input::InputContext* context = scene.Context(made.Value());
    REQUIRE(context != nullptr);
    REQUIRE(context->data.bindings.Size() == 2 && context->actions.Size() == 2);
    CHECK(context->data.bindings[0].action == fire.value);
    CHECK(context->data.bindings[1].action == jump.value);
    for (const input::InputBinding& binding : context->data.bindings) {
        CHECK(binding.key.IsEmpty() && binding.triggers.IsEmpty() && binding.modifiers.IsEmpty());
    }

    // 액션 객체와 바인딩이 이어져 있다.
    EditorPackageSet& packages = scene.scene.session.Packages();
    auto opened = packages.Open(made.Value());
    REQUIRE(opened);
    auto object = packages.Registry().FindChild(packages.Access(), opened.Value(), StringView());
    REQUIRE(object);
    input::InputContextBundle bundle(env.allocator);
    REQUIRE(
        input::CollectInputContext(packages.Registry(), packages.Access(), object.Value(), bundle));
    REQUIRE(bundle.actions.Size() == 2);
    CHECK(bundle.actions[0].id == fire.value && bundle.actions[1].id == jump.value);
}

// 빈 선택, 다른 형식이 섞인 선택, 없는 에셋은 오류이고 아무것도 만들지 않는다.
TEST(InputContextCreation_RejectsWrongSelectionWithoutLeftovers) {
    AssetEnv env;
    CreationScene scene(env);
    REQUIRE(scene.ready);
    const AssetId jump = scene.Create<input::InputAction>("/Game/Jump");
    const AssetId hit = scene.Create<input::HapticEffectAsset>("/Game/Hit");
    REQUIRE(!jump.IsNull() && !hit.IsNull());

    AssetOperationReport report(env.allocator);
    editor::EditorAssetSession& session = scene.scene.session;
    const auto empty = editor::CreateInputContext(session, "/Game/Made", {}, report);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);

    const AssetId mixed[] = {jump, hit};
    const auto wrongType = editor::CreateInputContext(session, "/Game/Made", mixed, report);
    CHECK(!wrongType && wrongType.Error() == ErrorCode::TypeMismatch);

    const AssetId missing[] = {jump, AssetId{{0x45494133, 2}}};
    CHECK(!editor::CreateInputContext(session, "/Game/Made", missing, report));
    CHECK(scene.IsFree("/Game/Made"));
}

} // namespace input_context_creation_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
