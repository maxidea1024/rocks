#include "CookProjectTestSupport.h"

#include <AssetDatabase/WorldObjectSoftReferenceCheck.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

// 쿠킹 쓰기의 World 객체 Soft 참조 거부 시험이다(Docs/Design/LevelPackage 4.3절 LP4c): 에디터
// 패키지 집합에 hook 표가 있으면 쿠킹 실행기가 색인·hook 표로 쓰기 검사를 만들어, 값 본문 대표
// 에셋(표지) 안 객체 경로를 가리키는 값은 그 대상의 쿠킹 오류 WorldObjectSoftReference(related =
// 대상 에셋)이고 게시하지 않는다. 경로 없는 값(에셋 자체)과 표지 없는 대상의 경로 값은 쿠킹된다.
// hook 표가 없는 집합은 검사하지 않는다. 처리기 문맥 칸(softReferenceCheck)은 기본 쓰기가 writer에
// 넘긴다.
using namespace rocks;
using namespace rocks::cook_project_test;
namespace cook_soft_reference_tests_file {

namespace {

TestAsset* Hero(ProjectScene& scene) noexcept {
    auto package = scene.set.Open(FixedId(HeroId));
    if (!package) {
        return nullptr;
    }

    ObjectRegistry& registry = scene.set.Registry();
    auto representative = registry.FindChild(registry.OwnerAccess(), package.Value(), StringView());
    return representative ? Pointer<TestAsset>(registry, representative.Value()) : nullptr;
}

bool HasWorldObjectError(const CookProjectResult& result) noexcept {
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == AssetDiagnosticCode::WorldObjectSoftReference &&
            !diagnostic.warning && diagnostic.asset == FixedId(HeroId) &&
            diagnostic.related == FixedId(DerivedId)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(CookProject_RejectsWorldObjectSoftReference) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetTypeHooks flag;
    flag.valueGraphRepresentative = true;
    auto registration = hooks.Register(IdOf<DerivedGameAsset>(), flag);
    REQUIRE(registration);
    ProjectScene scene(env, "cook-soft-world", true, &hooks);
    REQUIRE(scene.ready);
    TestAsset* hero = Hero(scene);
    REQUIRE(hero != nullptr);

    // 표지 대상(Derived) 안 경로: 쿠킹 오류, 게시하지 않는다.
    REQUIRE(hero->soft.TryAssign(FixedId(DerivedId), "Inside.Actor_3"));
    CookProjectResult rejected(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), rejected));
    CHECK(!rejected.published && rejected.HasErrors() && HasWorldObjectError(rejected));

    // 경로 없는 값(에셋 자체)과 표지 없는 대상(Base)의 경로 값은 쿠킹된다.
    REQUIRE(hero->soft.TryAssign(FixedId(DerivedId), ""));
    CookProjectResult whole(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), whole));
    CHECK(whole.published && !whole.HasErrors());
    REQUIRE(hero->soft.TryAssign(FixedId(BaseId), "Body"));
    CookProjectResult other(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), other));
    CHECK(other.published && !other.HasErrors());
}

// hook 표가 없는 집합은 검사하지 않는다(같은 값도 쿠킹된다).
TEST(CookProject_SoftReferenceCheckNeedsHooks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-soft-nohooks");
    REQUIRE(scene.ready);
    TestAsset* hero = Hero(scene);
    REQUIRE(hero != nullptr);
    REQUIRE(hero->soft.TryAssign(FixedId(DerivedId), "Inside.Actor_3"));
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result));
    CHECK(result.published && !result.HasErrors());
}

// 처리기 문맥의 검사는 기본 쓰기가 writer에 넘긴다(색인 + hook 표 검사 — 거부 진단은
// context.failure, related = 대상).
TEST(CookProcessor_DefaultWritePassesSoftReferenceCheck) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetTypeHooks flag;
    flag.valueGraphRepresentative = true;
    auto registration = hooks.Register(IdOf<DerivedGameAsset>(), flag);
    REQUIRE(registration);
    ProjectScene scene(env, "cook-soft-context");
    REQUIRE(scene.ready);
    TestAsset* hero = Hero(scene);
    REQUIRE(hero != nullptr);
    REQUIRE(hero->soft.TryAssign(FixedId(DerivedId), "Inside.Actor_3"));
    const EditorPackageInfo* info = scene.set.Find(FixedId(HeroId));
    REQUIRE(info != nullptr);
    auto entry = scene.index.FindById(FixedId(HeroId));
    REQUIRE(entry);

    WorldObjectSoftReferenceCheck check(scene.index, hooks);
    auto cook = [&](PackageSoftReferenceCheck* softCheck, AssetDiagnostic& failure) noexcept {
        MemoryPackageSink sink(env.allocator);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &scene.set.Registry();
        context.access = scene.set.Access();
        context.package = info->package;
        context.entry = entry.Value();
        context.index = &scene.index;
        context.profile = &scene.profile;
        context.cookerVersion = 1;
        context.bulkSource = info->store;
        context.sink = &sink;
        context.failure = &failure;
        context.softReferenceCheck = softCheck;
        return scene.processor.Cook(context);
    };

    AssetDiagnostic failure;
    CHECK(cook(&check, failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::WorldObjectSoftReference &&
          failure.related == FixedId(DerivedId));
    AssetDiagnostic unchecked;
    CHECK(cook(nullptr, unchecked));
}

} // namespace cook_soft_reference_tests_file
