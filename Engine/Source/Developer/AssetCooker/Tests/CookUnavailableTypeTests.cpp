#include "CookProjectTestSupport.h"
#include "CookRunScene.h"

#include <AssetCooker/CookProject.h>
#include <AssetDatabase/CookUnavailableType.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 게임이 모르는 플러그인 타입의 쿠킹 오류 시험이다(Docs/Design/BuildTargets 3.15절 BD66): export
// 타입과 처리기가 알린 본문 타입, 그 타입의 에셋을 참조만 하는 에셋은 통과, 그 타입을 가진 에셋의
// 키만 바뀜, 게시한 뒤 플러그인을 끄면 다시 쿠킹해 오류, 할당 실패.
using namespace rocks;

namespace cook_unavailable_type_tests_file {

using namespace rocks::editor_set_test;
using cook_project_test::ProjectScene;

namespace {

constexpr Guid BodyType{0x424f4459ull, 0x54595045ull};

// type 하나인 목록이다.
struct UnavailableList {
    UnavailableList(Allocator& allocator, TypeId type, bool isPluginEnabled) noexcept
        : rows(allocator) {
        CookUnavailableType row{.type = type,
                                .typeName = String(allocator),
                                .plugin = String(allocator),
                                .module = String(allocator),
                                .isPluginEnabled = isPluginEnabled};
        ready = row.typeName.TryAssign("Stone Wall").IsOk() &&
                row.plugin.TryAssign("Stones").IsOk() &&
                row.module.TryAssign("StoneEditor").IsOk() && rows.TryPushBack(Move(row)).IsOk();
    }

    Array<CookUnavailableType> rows;
    bool ready = false;
};

// Leaf의 본문에 BodyType이 든다고 알리는 처리기다(쿠킹은 기본과 같다). 볼 것이 없는 쿠킹이면 자리가
// 없다.
class BodyTypeProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        asked += context.bodyTypes != nullptr ? 1 : 0;
        if (context.bodyTypes != nullptr && context.entry->id == FixedId(LeafId)) {
            // 같은 타입을 두 번 알려도 진단은 하나다.
            for (int repeat = 0; repeat < 2; ++repeat) {
                if (auto pushed = context.bodyTypes->TryPushBack(BodyType); !pushed) {
                    return pushed;
                }
            }
        }

        return CookProcessor::Cook(context);
    }

    mutable uint32 asked = 0;
};

// 진단이 asset의 TypeNotInGame(related = type) 하나뿐인지다.
bool IsOnlyDiagnostic(Span<const CookDiagnostic> diagnostics, uint64 asset, TypeId type) noexcept {
    return diagnostics.Size() == 1 && diagnostics[0].code == AssetDiagnosticCode::TypeNotInGame &&
           !diagnostics[0].warning && diagnostics[0].asset == FixedId(asset) &&
           diagnostics[0].related == AssetId{type};
}

} // namespace

// Derived만 그 타입이다. Derived를 Hard로 쓰는 Hub와 나머지는 쿠킹된다. 플러그인이 꺼졌든 모듈만
// 들지 않든 같은 진단이다.
TEST(CookUnavailableType_ExportTypeFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    for (const bool isPluginEnabled : {false, true}) {
        CookRunScene scene(env, false, nullptr, false);
        REQUIRE(scene.ready);
        const TypeId type = GeneratedType<DerivedGameAsset>::Id();
        UnavailableList list(env.allocator, type, isPluginEnabled);
        REQUIRE(list.ready);
        scene.table.SetUnavailableTypes(list.rows.View());
        REQUIRE(scene.Prepare());
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
        CHECK(IsOnlyDiagnostic(result.diagnostics.View(), DerivedId, type));
        CHECK(result.HasErrors() && result.cooked == 7 && output.records.Size() == 7);
        CHECK(output.Of(DerivedId) == nullptr && output.Of(HubId) != nullptr);
    }
}

// 처리기가 알린 본문 타입도 막는다. 목록이 비면 처리기에 자리를 주지 않는다.
TEST(CookUnavailableType_BodyTypeFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BodyTypeProcessor processor;
    CookRunScene scene(env, false, &processor, false);
    REQUIRE(scene.ready && scene.Prepare());
    {
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
        CHECK(!result.HasErrors() && result.cooked == 8 && processor.asked == 0);
    }

    UnavailableList list(env.allocator, BodyType, false);
    REQUIRE(list.ready);
    scene.table.SetUnavailableTypes(list.rows.View());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(processor.asked == 8);
    CHECK(IsOnlyDiagnostic(result.diagnostics.View(), LeafId, BodyType));
    CHECK(result.cooked == 7 && output.Of(LeafId) == nullptr);
}

// 그 타입을 가진 에셋의 키만 바뀐다. 어느 에셋에도 없는 타입이면 모두 그대로다.
TEST(CookUnavailableType_OnlyItsAssetsChangeKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE(scene.ready && scene.Prepare());
    Array<CookKey> before(env.allocator);
    REQUIRE(before.TryAppend(scene.keys.keys.View()));
    REQUIRE(before.Size() == 8);

    const auto changed = [&](TypeId type, uint64 only) noexcept {
        UnavailableList list(env.allocator, type, false);
        scene.table.SetUnavailableTypes(list.rows.View());
        const bool prepared = list.ready && scene.Prepare();
        scene.table.SetUnavailableTypes({});
        if (!prepared || scene.keys.keys.Size() != before.Size()) {
            return false;
        }

        bool matches = true;
        for (usize index = 0; index < before.Size(); ++index) {
            const CookKey& now = scene.keys.keys[index];
            const bool isSame = now.cookKey == before[index].cookKey;
            matches = matches && now.asset == before[index].asset && now.hasKey &&
                      isSame == !(now.asset == FixedId(only));
        }

        return matches;
    };
    CHECK(changed(GeneratedType<DerivedGameAsset>::Id(), DerivedId));
    CHECK(changed(BodyType, 0));
}

// 플러그인이 켜져 있을 때 게시한 결과를 끈 뒤에 그대로 쓰지 않는다: Derived만 다시 쿠킹해 오류이고
// 게시본은 남는다. 다시 켜면 모두 재사용한다.
TEST(CookUnavailableType_DisablingAfterPublishFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-unavailable-publish");
    REQUIRE(scene.ready);
    CookProjectResult first(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), first));
    REQUIRE(first.published && first.cooked == 8);
    const Array<uint8> published = scene.Copy(cook_project_test::Manifest);

    const TypeId type = GeneratedType<DerivedGameAsset>::Id();
    UnavailableList list(env.allocator, type, false);
    REQUIRE(list.ready);
    scene.processors.SetUnavailableTypes(list.rows.View());
    CookProjectResult blocked(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), blocked));
    CHECK(!blocked.published && blocked.HasErrors());
    CHECK(IsOnlyDiagnostic(blocked.diagnostics.View(), DerivedId, type));
    CHECK(CookRunSameBytes(scene.Copy(cook_project_test::Manifest), published));

    scene.processors.SetUnavailableTypes({});
    CookProjectResult again(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), again));
    CHECK(again.published && again.cooked == 0 && again.reused == 8);
}

// 할당 실패는 OutOfMemory이고, 실패가 없으면 진단이 그대로다.
TEST(CookUnavailableType_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BodyTypeProcessor processor;
    CookRunScene scene(env, false, &processor, false);
    UnavailableList list(env.allocator, BodyType, true);
    REQUIRE(scene.ready && list.ready);
    scene.table.SetUnavailableTypes(list.rows.View());
    REQUIRE(scene.Prepare());
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookRunOutput output(env.allocator);
        CookRunResult result(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> cooked = CookPackages(failing, scene.Request(output), result);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(cooked);
            CHECK(IsOnlyDiagnostic(result.diagnostics.View(), LeafId, BodyType));
            break;
        }

        ++failures;
        CHECK(!cooked && cooked.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(failures > 0);
}

} // namespace cook_unavailable_type_tests_file
