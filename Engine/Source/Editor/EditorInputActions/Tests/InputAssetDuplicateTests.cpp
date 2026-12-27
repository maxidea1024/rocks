#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <InputActions/InputContextCollect.h>
#include <TestSupport/Test.h>

// 입력 에셋을 만들고 복제한 뒤의 실효 id 시험이다(Docs/Design/InputActions 9.9절 IAD20 — IA6c1).
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetCreateInitArgs;
using editor::AssetCreateInitializer;
using editor::AssetOperationReport;
namespace input_asset_duplicate_tests_file {

namespace {

constexpr Guid EmbeddedId{0x45494132, 1};
constexpr Guid WrittenId{0x45494132, 2};

struct DuplicateScene {
    explicit DuplicateScene(AssetEnv& target) noexcept
        : env(target), scene(target, "input-duplicate", "input-duplicate-engine") {
        ready = input::RegisterInputActionsTypes(env.modules).IsOk() &&
                scene.Prepare(env, nullptr) && scene.Open(env);
    }

    // path에 T를 만들고 그 id를 돌려준다. 실패하면 null이다.
    template <class T>
    AssetId Create(StringView path, const AssetCreateInitializer& fill) noexcept {
        AssetOperationReport report(env.allocator);
        return scene.session.CreateAsset(path, TypeIdOf<T>(), fill, report).IsOk() ? report.id
                                                                                   : AssetId{};
    }

    AssetId Duplicate(StringView path) noexcept {
        AssetOperationReport report(env.allocator);
        return scene.session.Duplicate(path, report).IsOk() ? report.id : AssetId{};
    }

    // id 패키지의 대표 에셋이다. 열지 못하면 null이다.
    ObjectHandle Representative(AssetId id) noexcept {
        EditorPackageSet& packages = scene.session.Packages();
        auto opened = packages.Open(id);
        if (!opened) {
            return ObjectHandle{};
        }

        auto asset = packages.Registry().FindChild(packages.Access(), opened.Value(), StringView());
        return asset ? asset.Value() : ObjectHandle{};
    }

    template <class T>
    T* Asset(AssetId id) noexcept {
        return Pointer<T>(scene.session.Packages().Registry(), Representative(id));
    }

    AssetEnv& env;
    SessionScene scene;
    bool ready = false;
};

} // namespace

// 액션·컨텍스트·진동을 복제하면 id가 적혀 있어도 실효 id는 저마다의 AssetId다.
TEST(InputAssetDuplicate_CopiesHaveTheirOwnId) {
    AssetEnv env;
    DuplicateScene scene(env);
    REQUIRE(scene.ready);
    const AssetId action = scene.Create<input::InputAction>(
        "/Game/Jump",
        AssetCreateInitializer::CreateLambda([](const AssetCreateInitArgs& args) noexcept {
            Pointer<input::InputAction>(args.packages.Registry(), args.object)->id = WrittenId;
            return Result<void>::Success();
        }));
    const AssetId context = scene.Create<input::InputContext>(
        "/Game/Walk",
        AssetCreateInitializer::CreateLambda([](const AssetCreateInitArgs& args) noexcept {
            Pointer<input::InputContext>(args.packages.Registry(), args.object)->id = WrittenId;
            return Result<void>::Success();
        }));
    const AssetId haptic = scene.Create<input::HapticEffectAsset>(
        "/Game/Hit",
        AssetCreateInitializer::CreateLambda([](const AssetCreateInitArgs& args) noexcept {
            Pointer<input::HapticEffectAsset>(args.packages.Registry(), args.object)->effect.id =
                WrittenId;
            return Result<void>::Success();
        }));
    REQUIRE(!action.IsNull() && !context.IsNull() && !haptic.IsNull());
    const AssetId actionCopy = scene.Duplicate("/Game/Jump");
    const AssetId contextCopy = scene.Duplicate("/Game/Walk");
    const AssetId hapticCopy = scene.Duplicate("/Game/Hit");
    REQUIRE(!actionCopy.IsNull() && !contextCopy.IsNull() && !hapticCopy.IsNull());
    CHECK(actionCopy != action && contextCopy != context && hapticCopy != haptic);

    for (const AssetId id : {action, actionCopy}) {
        const auto* value = scene.Asset<input::InputAction>(id);
        REQUIRE(value != nullptr);
        CHECK(value->EffectiveId() == id.value && value->id == WrittenId);
    }

    for (const AssetId id : {context, contextCopy}) {
        const auto* value = scene.Asset<input::InputContext>(id);
        REQUIRE(value != nullptr);
        CHECK(value->EffectiveId() == id.value && value->id == WrittenId);
    }

    for (const AssetId id : {haptic, hapticCopy}) {
        const auto* value = scene.Asset<input::HapticEffectAsset>(id);
        REQUIRE(value != nullptr);
        CHECK(value->EffectiveId() == id.value && value->effect.id == WrittenId);
    }
}

// 하위 객체 액션이 든 컨텍스트를 복제하면 하위 액션의 id가 그대로라 사본의 바인딩이 이어진다.
TEST(InputAssetDuplicate_EmbeddedActionStaysBound) {
    AssetEnv env;
    DuplicateScene scene(env);
    REQUIRE(scene.ready);
    const AssetId context = scene.Create<input::InputContext>(
        "/Game/Walk",
        AssetCreateInitializer::CreateLambda([&env](const AssetCreateInitArgs& args) noexcept {
            ObjectRegistry& registry = args.packages.Registry();
            const ObjectHandle embedded = Make<input::InputAction>(
                registry, TypeIdOf<input::InputAction>(), args.object, "Fire");
            input::InputAction* action = Pointer<input::InputAction>(registry, embedded);
            input::InputContext* value = Pointer<input::InputContext>(registry, args.object);
            if (action == nullptr || value == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            action->id = EmbeddedId;
            input::InputBinding binding(env.allocator);
            binding.action = EmbeddedId;
            if (!binding.key.TryAssign("SpaceBar") ||
                !value->data.bindings.TryPushBack(Move(binding)) ||
                !WithBorrow<input::InputContext>(
                    registry, args.object, [&](input::InputContext& owner) {
                        return registry
                            .AddReference(registry.OwnerAccess(), args.object, owner.actions,
                                          embedded)
                            .IsOk();
                    })) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }));
    REQUIRE(!context.IsNull());
    const AssetId copy = scene.Duplicate("/Game/Walk");
    REQUIRE(!copy.IsNull());

    EditorPackageSet& packages = scene.scene.session.Packages();
    for (const AssetId id : {context, copy}) {
        const ObjectHandle handle = scene.Representative(id);
        REQUIRE(!handle.IsNull());
        input::InputContextBundle bundle(env.allocator);
        REQUIRE(input::CollectInputContext(packages.Registry(), packages.Access(), handle, bundle));
        CHECK(bundle.id == id.value);
        REQUIRE(bundle.actions.Size() == 1);
        CHECK(bundle.actions[0].id == EmbeddedId);
        CHECK(input::ValidateInputContextBundle(bundle));
    }

    // 두 컨텍스트의 하위 액션은 서로 다른 객체다.
    const auto* original = scene.Asset<input::InputContext>(context);
    const auto* copied = scene.Asset<input::InputContext>(copy);
    REQUIRE(original != nullptr && copied != nullptr);
    CHECK(original->actions[0] != copied->actions[0]);
}

} // namespace input_asset_duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
