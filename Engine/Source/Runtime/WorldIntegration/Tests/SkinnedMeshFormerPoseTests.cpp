#include "SkinnedMeshTestSupport.h"

#include <AnimationRuntime/SkinningMatrices.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// LOD가 바뀐 프레임의 이전 skinning 행렬 시험이다(Docs/Design/EngineRuntime 30.9.7절 ML5c). 본을
// x축으로만 옮겨 이전 자리를 손으로 계산한다. 본 배치를 옮기는 규칙 자체는
// SkinningOutput_RemapPrevious가 시험한다.
namespace rocks::test {

namespace skinned_mesh_former_pose_tests_file {

using rocks::test::skinned_mesh_component_tests_file::Fixture;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SettingsFixture;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

constexpr int32 FormerLodCount = 3;
constexpr int32 FormerFineLod = 0;
constexpr int32 FormerMiddleLod = 1;
// 루트만 있다. 다른 LOD는 루트와 팔이다.
constexpr int32 FormerCoarseLod = 2;

struct FormerPoseRig {
    // 아래 둘은 파생 컴포넌트가 쓴다.
    struct DiscardAccess : PoseableMeshComponent {
        using PoseableMeshComponent::DiscardPoseMotion;
        using PoseableMeshComponent::MarkSkinningDirty;
    };

    FormerPoseRig() noexcept : settings(fixture), assets(fixture) {
        ready = fixture.registered && settings.ready && assets.ready && assets.AllowEveryLod() &&
                fixture.world->Initialize().IsOk();
        component = ready ? fixture.AddPoseable() : ObjectHandle{};
        ready = !component.IsNull() && ApplyMesh();
    }

    template <class Edit>
    bool With(Edit&& edit) noexcept {
        const Result<bool> result = fixture.world->With<PoseableMeshComponent>(component, edit);
        return result && result.Value();
    }

    // 새 공유 사본을 넣는다. 세대가 달라 앞 메시와 이어지지 않는다.
    bool ApplyMesh() noexcept {
        constexpr bool RootOnlyLastLod = true;
        const SharedPtr<const SkinnedMeshShared> mesh = assets.ReadWithLods(
            fixture.allocator, static_cast<uint32>(FormerLodCount), 0, {}, RootOnlyLastLod);
        return mesh && With([&](PoseableMeshComponent& value) noexcept {
                   SoftObjectRef<SkinnedAsset> hero(fixture.allocator);
                   return hero.TryAssign(HeroAsset, {}).IsOk() &&
                          value.SetSkinnedAsset(hero).IsOk() &&
                          value.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
               });
    }

    // LOD와 자세를 정하고 frame을 계산한다. 값은 component 공간의 x다. 같은 frame을 다시 부르면 그
    // 프레임의 다음 갱신이다.
    bool Frame(uint64 frame, int32 lod, double root, double arm) noexcept {
        return With([&](PoseableMeshComponent& value) noexcept {
            const Name rootName = assets.Intern("root");
            const Name armName = assets.Intern("arm");
            if (!value.SetForcedLodModel(lod + 1) ||
                !value.SetBoneLocationByName(rootName, Vec3d(root, 0.0, 0.0),
                                             BoneSpace::Component) ||
                !value.SetBoneLocationByName(armName, Vec3d(arm, 0.0, 0.0), BoneSpace::Component)) {
                return false;
            }

            TickContext context;
            context.frameIndex = frame;
            value.OnTick(context);
            return value.RenderLod() == lod && value.SkinningLod() == lod &&
                   value.SkinningFrame() == frame;
        });
    }

    static bool IsAt(Span<const SkinningMatrix> matrices, usize bone, double x) noexcept {
        constexpr double MaxError = 1.0e-3;
        return bone < matrices.Size() &&
               math::Abs(static_cast<double>(matrices[bone].columns[0][3]) - x) < MaxError;
    }

    // 이전 행렬에서 루트와 팔의 자리다.
    bool WasAt(double root, double arm) noexcept {
        return With([&](PoseableMeshComponent& value) noexcept {
            const Span<const SkinningMatrix> previous = value.SkinningHistory().Previous();
            return previous.Size() == 2 && IsAt(previous, 0, root) && IsAt(previous, 1, arm);
        });
    }

    // 루트만 있는 LOD에서 루트의 지금 자리와 이전 자리다.
    bool RootMoved(double now, double before) noexcept {
        return With([&](PoseableMeshComponent& value) noexcept {
            const SkinningMatrixHistory& history = value.SkinningHistory();
            return history.Current().Size() == 1 && history.Previous().Size() == 1 &&
                   IsAt(history.Current(), 0, now) && IsAt(history.Previous(), 0, before);
        });
    }

    Fixture fixture;
    SettingsFixture settings;
    SkinnedAssets assets;
    ObjectHandle component{};
    bool ready = false;
};

} // namespace skinned_mesh_former_pose_tests_file

using namespace skinned_mesh_former_pose_tests_file;

// 거칠어질 때는 지난 행렬을 그대로 옮긴다. 고와질 때 앞 LOD에 없던 팔은 루트를 따라 움직인 것으로
// 본다. 그다음 프레임부터는 보통 이력이다.
TEST(SkinnedMesh_LodChangeKeepsMotion) {
    FormerPoseRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Frame(1, FormerFineLod, 0.0, 10.0));
    REQUIRE(rig.Frame(2, FormerFineLod, 1.0, 20.0));
    CHECK(rig.WasAt(0.0, 10.0));
    REQUIRE(rig.Frame(3, FormerCoarseLod, 5.0, 30.0));
    CHECK(rig.RootMoved(5.0, 1.0));
    REQUIRE(rig.Frame(4, FormerFineLod, 8.0, 50.0));
    // 팔은 루트에서 42 떨어져 있고, 루트는 5에 있었다.
    CHECK(rig.WasAt(5.0, 47.0));
    REQUIRE(rig.Frame(5, FormerFineLod, 8.0, 60.0));
    CHECK(rig.WasAt(8.0, 50.0));
    // 본이 같은 LOD 사이다.
    REQUIRE(rig.Frame(6, FormerMiddleLod, 9.0, 61.0));
    CHECK(rig.WasAt(8.0, 60.0));
}

// LOD가 바뀐 프레임에 다시 갱신하면 새 자세로 다시 구한다. 그 프레임에 LOD가 또 바뀌어도 지난
// 프레임에 그린 행렬에서 구한다.
TEST(SkinnedMesh_LodChangeKeepsMotionWhenRefreshedAgain) {
    FormerPoseRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Frame(1, FormerCoarseLod, 0.0, 10.0));
    REQUIRE(rig.Frame(2, FormerCoarseLod, 1.0, 20.0));
    REQUIRE(rig.Frame(3, FormerFineLod, 3.0, 40.0));
    CHECK(rig.WasAt(1.0, 38.0));
    REQUIRE(rig.Frame(3, FormerFineLod, 6.0, 50.0));
    CHECK(rig.WasAt(1.0, 45.0));
    REQUIRE(rig.Frame(3, FormerMiddleLod, 7.0, 60.0));
    CHECK(rig.WasAt(1.0, 54.0));
    // 처음의 LOD로 돌아와도 같다.
    REQUIRE(rig.Frame(3, FormerCoarseLod, 7.5, 60.0));
    CHECK(rig.RootMoved(7.5, 1.0));
    REQUIRE(rig.Frame(4, FormerFineLod, 10.0, 70.0));
    CHECK(rig.WasAt(7.5, 67.5));

    // LOD가 그대로인 프레임을 갱신한 뒤, 같은 프레임에 바뀐다. 그 프레임의 이전 행렬을 옮긴다.
    REQUIRE(rig.Frame(5, FormerFineLod, 11.0, 80.0));
    REQUIRE(rig.Frame(5, FormerMiddleLod, 12.0, 90.0));
    CHECK(rig.WasAt(10.0, 70.0));
}

// 이어지지 않으면 이전은 지금이다.
TEST(SkinnedMesh_LodChangeWithoutFormerFrame) {
    FormerPoseRig rig;
    REQUIRE(rig.ready);
    // 첫 프레임에 바뀐다.
    REQUIRE(rig.Frame(1, FormerCoarseLod, 0.0, 10.0));
    REQUIRE(rig.Frame(1, FormerFineLod, 1.0, 20.0));
    CHECK(rig.WasAt(1.0, 20.0));
    // 건너뛴 프레임이다.
    REQUIRE(rig.Frame(3, FormerCoarseLod, 5.0, 30.0));
    CHECK(rig.RootMoved(5.0, 5.0));

    // 순간 이동한 프레임이다. 다시 갱신해도 되살리지 않는다.
    REQUIRE(rig.With([](PoseableMeshComponent& value) noexcept {
        (value.*(&FormerPoseRig::DiscardAccess::MarkSkinningDirty))();
        (value.*(&FormerPoseRig::DiscardAccess::DiscardPoseMotion))();
        return true;
    }));
    REQUIRE(rig.Frame(4, FormerFineLod, 8.0, 50.0));
    CHECK(rig.WasAt(8.0, 50.0));
    REQUIRE(rig.Frame(4, FormerFineLod, 9.0, 60.0));
    CHECK(rig.WasAt(9.0, 60.0));
    REQUIRE(rig.Frame(5, FormerCoarseLod, 10.0, 70.0));
    CHECK(rig.RootMoved(10.0, 9.0));

    // 메시를 바꾸면 LOD가 달라도 앞 메시의 행렬을 쓰지 않는다.
    REQUIRE(rig.ApplyMesh());
    REQUIRE(rig.Frame(6, FormerFineLod, 11.0, 80.0));
    CHECK(rig.WasAt(11.0, 80.0));
}

// 지난 행렬을 둘 메모리가 없어도 지금 행렬은 맞고, 다음 프레임부터 다시 이어진다.
TEST(SkinnedMesh_LodChangeSurvivesAllocationFailure) {
    bool lostMotion = false;
    bool failed = true;
    constexpr uint64 MaxAttempts = 32;
    uint64 attempt = 1;
    for (; failed && attempt < MaxAttempts; ++attempt) {
        FormerPoseRig rig;
        REQUIRE(rig.ready);
        REQUIRE(rig.Frame(1, FormerFineLod, 0.0, 10.0));
        REQUIRE(rig.Frame(2, FormerFineLod, 1.0, 20.0));
        rig.fixture.worldAllocator.FailOnAttempt(attempt);
        const bool refreshed = rig.Frame(3, FormerCoarseLod, 5.0, 30.0);
        failed = rig.fixture.worldAllocator.Attempts() >= attempt;
        rig.fixture.worldAllocator.DisableFailure();
        REQUIRE(refreshed);
        const bool isLost = rig.RootMoved(5.0, 5.0);
        CHECK(isLost || rig.RootMoved(5.0, 1.0));
        CHECK(failed || !isLost);
        lostMotion = lostMotion || isLost;
        REQUIRE(rig.Frame(4, FormerFineLod, 8.0, 50.0));
        CHECK(rig.WasAt(5.0, 47.0));
    }

    CHECK(lostMotion && attempt < MaxAttempts);
}

} // namespace rocks::test
