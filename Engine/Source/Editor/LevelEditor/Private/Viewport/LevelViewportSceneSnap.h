#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {
class World;
}

namespace rocks::editor {

class EditorViewportSnapping;

// 광선이 맞은 면이다.
struct LevelSurfaceHit {
    // 맞은 점(월드 cm)과 면의 바깥 법선(단위)이다.
    Vec3d point{};
    Vec3d normal = Vec3d::UnitZ();
    ObjectHandle actor{};
};

// 면에 맞춰 놓는 규칙이다.
struct LevelSurfaceOptions {
    // 면에서 띄우는 거리(cm)다.
    double offset = 0.0;
    // 회전을 법선에 맞춘다.
    bool alignRotation = true;
};

// 면에 맞춘 자리다.
struct LevelSurfacePlace {
    Vec3d location{};
    Quatd rotation = Quatd::Identity();
};

// rotation을 돌려 그 modelAxis(단위)가 normal(단위)을 보게 한다(UE FindActorAlignmentRotation).
// 먼저 세로로, 그래도 어긋나면 world Z 둘레로 돌려 옆으로 기우는 것을 줄인다.
//
// 사용 예:
//   const Quatd up = AlignAxisToNormal(start, Vec3d::UnitZ(), hit.normal);
Quatd AlignAxisToNormal(const Quatd& rotation, const Vec3d& modelAxis,
                        const Vec3d& normal) noexcept;

// 장면을 아는 스냅이다(Docs/Design/RocksStrata 42.11절 7·8·10): 표면과 Actor. 격자 맞춤은
// EditorViewportGizmoDrag가 먼저 한다.
//
// 사용 예:
//   LevelViewportSceneSnap snap(allocator);
//   if (snap.Ignore(world, movedComponents)) {
//       const auto hit = snap.TraceView(world, projection, pixel);
//       // hit이 있으면 PlaceOnSurface(world, component, hit, rotation, options)
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class LevelViewportSceneSnap final {
public:
    explicit LevelViewportSceneSnap(Allocator& allocator) noexcept;

    LevelViewportSceneSnap(const LevelViewportSceneSnap&) = delete;
    LevelViewportSceneSnap& operator=(const LevelViewportSceneSnap&) = delete;

    // 움직이는 컴포넌트들과 그 아래에 붙은 것을 광선에서 뺀다(앞의 목록은 지운다). 루트 컴포넌트면
    // 그 Actor 전체다. 오류: 목록 할당 실패(목록은 빈다).
    Result<void> Ignore(World& world, Span<const ObjectHandle> moved) noexcept;
    // Ignore가 뺀 것인지다. component가 null이면 actor만 본다.
    bool IsIgnored(ObjectHandle actor, ObjectHandle component) const noexcept;

    // 화면의 pixel(물리 픽셀)을 지나는 광선이 맞은 가장 가까운 면이다. 볼륨, 충돌 도형, 보이지 않는
    // 것, 미리보기, 시작부터 파고든 것은 맞지 않는다. 없으면 빈 값이다.
    Optional<LevelSurfaceHit> TraceView(World& world, const EditorViewportProjection& projection,
                                        const Vec2d& pixel) noexcept;
    // point를 지나는 axis(단위) 직선이 화면 안에서 처음 맞은 면이다. 보는 쪽에서 들어간다(평면
    // 끌기).
    Optional<LevelSurfaceHit> TraceAlong(World& world, const EditorViewportProjection& projection,
                                         const Vec3d& point, const Vec3d& axis) noexcept;

    // part를 pixel까지 끌어 pivot이 translation만큼 옮겨질 때, 맞출 Actor가 있으면 맞춘 이동이다(UE
    // FGizmoTransformSnapper). 축과 평면 끌기는 커서, 화면 끌기는 기즈모의 새 자리로 광선을 쏜다.
    // 화면에서 가장 가까운 Actor의 자리가 distancePixels 안이 아니면 빈 값이다.
    Optional<Vec3d> SnapToActor(World& world, const EditorViewportProjection& projection,
                                const EditorViewportGizmoDragInfo& drag, const Vec3d& translation,
                                double distancePixels) noexcept;

private:
    // start에서 end까지 맞은 것 중 받을 수 있는 것만 hits_에 남긴다(가까운 차례).
    void Trace(World& world, const Vec3d& start, const Vec3d& end) noexcept;
    Optional<LevelSurfaceHit> Nearest(World& world, const Vec3d& start, const Vec3d& end) noexcept;

    Array<ObjectHandle> ignoredActors_;
    Array<ObjectHandle> ignoredComponents_;
    Array<HitResult> hits_;
};

// startRotation이던 component를 hit에 놓을 자리다(UE
// FActorPositioning::GetSurfaceAlignedTransform). component가 Actor의 루트이면 종류에 따라 면에
// 박히지 않게 띄운다(충돌 도형은 크기, 빛은 50cm). 메시와 그 밖의 것은 위쪽, 빛과 데칼은 앞쪽의
// 반대를 법선에 맞춘다.
LevelSurfacePlace PlaceOnSurface(World& world, ObjectHandle component, const LevelSurfaceHit& hit,
                                 const Quatd& startRotation,
                                 const LevelSurfaceOptions& options) noexcept;

// 끌어 놓은 에셋의 자리다.
struct LevelDropPlace {
    Vec3d location{};
    // 맞출 면의 법선이다. 회전을 맞추지 않으면 비어 있다.
    Optional<Vec3d> normal;
};

// pixel에 놓은 에셋의 자리를 스냅 설정에 맞춘다(42.11절 10). location은 picking이 준 자리다. 표면
// 스냅이 켜져 있고 광선이 면을 맞혔으면 그 면에 놓는다. 이동 격자가 켜져 있으면 world 격자점에
// 맞춘다. snapping이 null이면 location 그대로다.
LevelDropPlace SnapLevelDrop(World& world, LevelViewportSceneSnap& snap,
                             const EditorViewportSnapping* snapping,
                             const EditorViewportCamera& camera, IntVec2 viewSize, IntVec2 pixel,
                             const Vec3d& location) noexcept;
// place에 놓을 actor 타입의 회전이다(데칼은 앞쪽의 반대, 그 밖은 위쪽을 면에 맞춘다).
Quatd LevelDropRotation(const LevelDropPlace& place, TypeId actor) noexcept;

} // namespace rocks::editor
