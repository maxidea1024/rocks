#include "AnimationCompositionLoadTestSupport.h"

// 공유 스킨 사본의 대표 메시 객체(SkinnedMeshShared::sourceMesh)와 공개 사본
// (LoadedSkinnedMeshShared) 시험이다(Docs/Design/EngineRuntime 38장 — Plume PUD382). 로드 통지가
// 사본을 만든 메시 객체를 적고, 같은 메시를 쓰는 컴포넌트는 같은 객체를, 다른 메시는 다른 객체를
// 본다. 메시를 비우면 사본도 없다.
namespace rocks::test {
namespace skinned_mesh_source_mesh_tests_file {

using namespace composition_load_fixture;

namespace {

// 컴포넌트의 공유 사본 포인터와 그 대표 메시다(사본이 없으면 null·빈 handle).
struct SharedView {
    const SkinnedMeshShared* shared = nullptr;
    ObjectHandle source{};
};

SharedView ViewOf(LoadRig& rig, ObjectHandle component) noexcept {
    SharedView view;
    CHECK(rig.With(component, [&](SkeletalMeshComponent& c) noexcept {
        const SharedPtr<const SkinnedMeshShared>& shared = c.LoadedSkinnedMeshShared();
        view.shared = shared.Get();
        view.source = shared ? shared->sourceMesh : ObjectHandle{};
        // 공개 사본과 raw 포인터는 같은 사본이다.
        return view.shared == c.LoadedSkinnedMesh();
    }));
    return view;
}

} // namespace

TEST(SkinnedMeshSourceMesh_RecordsLoadedMeshObject) {
    LoadRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.SpawnHero());
    const SharedView hero = ViewOf(rig, rig.hero);
    REQUIRE(hero.shared != nullptr);
    CHECK(!hero.source.IsNull());

    // 같은 메시를 쓰는 둘째 컴포넌트는 같은 메시 객체를 본다.
    ObjectHandle second{};
    Recorder secondRecorder(rig.allocator);
    REQUIRE(rig.Spawn(HeroMesh, second, secondRecorder) && rig.Settle());
    const SharedView same = ViewOf(rig, second);
    REQUIRE(same.shared != nullptr);
    CHECK(same.source == hero.source);

    // 다른 메시(같은 스켈레톤)는 다른 객체다.
    ObjectHandle twin{};
    Recorder twinRecorder(rig.allocator);
    REQUIRE(rig.Spawn(TwinMesh, twin, twinRecorder) && rig.Settle());
    const SharedView other = ViewOf(rig, twin);
    REQUIRE(other.shared != nullptr);
    CHECK(!other.source.IsNull() && other.source != hero.source);

    // 메시를 바꾸면 새 사본은 새 객체를 적고, 옛 사본을 쥔 쪽 값은 그대로다(공개 SharedPtr가
    // 수명을 쥔다).
    SharedPtr<const SkinnedMeshShared> held;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        held = c.LoadedSkinnedMeshShared();
        return static_cast<bool>(held);
    }));
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh) && rig.Settle());
    const SharedView swapped = ViewOf(rig, rig.hero);
    REQUIRE(swapped.shared != nullptr);
    CHECK(swapped.source == other.source && swapped.source != hero.source);
    CHECK(held.Get() == hero.shared && held->sourceMesh == hero.source);
    held.Reset();

    // 메시를 비우면 사본이 없다.
    REQUIRE(rig.SetMesh(second, 0) && rig.Settle());
    const SharedView cleared = ViewOf(rig, second);
    CHECK(cleared.shared == nullptr && cleared.source.IsNull());
}

} // namespace skinned_mesh_source_mesh_tests_file
} // namespace rocks::test
