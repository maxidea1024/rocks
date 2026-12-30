// 스크립트 brush의 실패를 거두고 다시 해 보는 때의 시험이다(Docs/Design/Terrain 18.6절, 18.7절 —
// 에디터 데이터 빌드): 되돌린 brush, 상태를 읽지 못한 지형, 만들 수 없는 입력, 스스로 바뀌는 brush.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/Vector3.h>
#include <TerrainTools/ScriptBrush/TerrainBrushCodeSource.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainEditorBrushRunTestSupport.h"

namespace rocks::test::terrain_editor::brush_retry_tests_file {

namespace {

constexpr int32 RetryRaise = 40;

// 실패시킬 수 있는 코드의 소스다.
class RetryCode final : public TerrainBrushCodeSource {
public:
    Result<ContentHash> CodeHash(const TypeId&) const noexcept override {
        return error == ErrorCode::None ? Result<ContentHash>::Success(ContentHash{})
                                        : Result<ContentHash>::Failure(error);
    }

    ErrorCode error = ErrorCode::None;
};

void RetryMove(BrushRunScene& scene, ObjectHandle brush, double x) noexcept {
    scene.Change(brush, [x](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(x, 0.0, 0.0)));
    });
}

} // namespace

// 실패한 brush를 앞의 자리로 되돌리면 앞의 결과가 맞는 값이다. 실패를 목록에서 거두고 그리지
// 않는다.
TEST(TerrainEditorBrushes_UndoneChangeClearsFailure) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, RetryRaise);
    scene.Settle();
    scene.OnRender(brush, [](TestTerrainBrush&, const TerrainBrushLayer&) noexcept -> Result<void> {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    });
    RetryMove(scene, brush, 100.0);
    scene.Settle();
    REQUIRE(scene.Brushes().Failures().Size() == 1);
    const uint32 rendered = scene.Rendered(brush);
    RetryMove(scene, brush, 0.0);
    scene.Settle();
    CHECK(scene.Brushes().Failures().IsEmpty());
    CHECK(scene.Rendered(brush) == rendered);
    CHECK(scene.IsFlat(BrushRunFlat + RetryRaise) && scene.IsCurrent(1));

    // 맞는 결과를 다시 그리라는 요청이 실패한 것은 남는다.
    scene.Brushes().RequestAll();
    scene.Settle();
    scene.Frame();
    CHECK(scene.Brushes().Failures().Size() == 1);
}

// brush의 상태를 읽지 못한 지형은 프레임마다 되풀이하지 않고, 다시 하라고 하면 한 번 더 읽는다.
TEST(TerrainEditorBrushes_RequestReadsFailedTerrainAgain) {
    RetryCode code;
    code.error = ErrorCode::NotReady;
    BrushRunScene scene;
    REQUIRE(scene.ready);
    scene.Brushes().SetCodeSource(&code);
    (void)scene.AddRaise(OpsBase, RetryRaise);
    scene.Settle();
    scene.Frame();
    CHECK(scene.renderer.groups == 0 && scene.editor.EditorWarnings() == 1);
    // 여전히 실패하면 한 번 더 알린다.
    scene.Brushes().RequestAll();
    scene.Settle();
    scene.Frame();
    CHECK(scene.renderer.groups == 0 && scene.editor.EditorWarnings() == 2);
    code.error = ErrorCode::None;
    scene.Settle();
    CHECK(scene.renderer.groups == 0);
    scene.Brushes().RetryFailed();
    scene.Settle();
    CHECK(scene.renderer.groups == 1 && scene.editor.EditorWarnings() == 2);
    CHECK(scene.IsFlat(BrushRunFlat + RetryRaise) && scene.IsCurrent(1));
    scene.Brushes().SetCodeSource(nullptr);
}

// 입력을 만들 수 없는 단은 병합마다 다시 해 보지만 같은 까닭을 거듭 알리지 않는다.
TEST(TerrainEditorBrushes_LastingInputFailureWarnsOnce) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    ObjectHandle root{};
    REQUIRE(scene.GetWorld().With<Actor>(
        scene.editor.scene.owner, [&](Actor& actor) noexcept { root = actor.RootComponent(); }));
    // 높이가 없는 지형이다.
    REQUIRE(scene.GetWorld().With<SceneComponent>(root, [](SceneComponent& component) noexcept {
        CHECK(component.SetRelativeScale(Vec3d(1.0, 1.0, 0.0)));
    }));
    (void)scene.AddRaise(OpsBase, RetryRaise);
    scene.Settle();
    const auto isListed = [&]() noexcept {
        const Span<const TerrainBrushFailure> failures = scene.Brushes().Failures();
        return failures.Size() == 1 && failures[0].reason == TerrainBrushFailureReason::Input &&
               failures[0].error == ErrorCode::InvalidArgument;
    };
    CHECK(isListed() && scene.editor.EditorWarnings() == 1);
    for (int32 step = 1; step <= 2; ++step) {
        scene.SetBase(static_cast<uint16>(OpsBaseHeight + step));
        scene.Settle();
        CHECK(isListed() && scene.editor.EditorWarnings() == 1);
    }

    CHECK(scene.renderer.groups == 0 && scene.renderer.LiveCount() == 0);
}

// 두 종류를 바꾸며 부를 때마다 스스로 옮기는 brush도 멈춘다. 한 종류만 그리면 다른 종류가 낡으므로
// 둘을 함께 그려 끝낸다.
TEST(TerrainEditorBrushes_SelfChangingBrushOfBothKindsStops) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, 0);
    scene.Change(brush,
                 [](TestTerrainBrush& value) noexcept { CHECK(value.SetAffectsVisibility(true)); });
    scene.OnRender(brush,
                   [](TestTerrainBrush& value, const TerrainBrushLayer&) noexcept -> Result<void> {
                       return value.SetActorLocation(value.ActorLocation() + Vec3d(1.0, 0.0, 0.0));
                   });
    scene.Settle();
    CHECK(scene.renderer.groups == 1 && scene.Rendered(brush) == 2 && scene.IsCurrent(1));
    // 높이의 입력만 바뀐다: 높이만 그린 뒤 둘을 함께 그린다.
    scene.SetBase(static_cast<uint16>(OpsBaseHeight + 10));
    scene.Settle();
    CHECK(scene.renderer.groups == 3 && scene.Rendered(brush) == 5);
    CHECK(scene.IsCurrent(1));
}

} // namespace rocks::test::terrain_editor::brush_retry_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
