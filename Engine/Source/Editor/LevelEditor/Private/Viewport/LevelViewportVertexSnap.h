#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
}

namespace rocks::editor {

class LevelViewportSceneSnap;
class SceneViewElements;

// 월드 축에 나란한 상자(cm)다. 아무것도 넣지 않았으면 비어 있다.
struct LevelSnapBox {
    bool IsEmpty() const noexcept {
        return isEmpty;
    }

    void Include(const Vec3d& point) noexcept;
    void Include(const LevelSnapBox& other) noexcept;
    bool Contains(const Vec3d& point) const noexcept;
    bool Intersects(const LevelSnapBox& other) const noexcept;

    Vec3d low{};
    Vec3d high{};
    bool isEmpty = true;
};

// actor의 그릴 수 있는 컴포넌트를 모두 감싼 상자다.
LevelSnapBox LevelSnapBoxOf(World& world, ObjectHandle actor) noexcept;

// 정점에 맞출 걸음 하나다.
struct LevelVertexDrag {
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    // 커서(물리 픽셀)다.
    Vec2d pixel{};
    // 기즈모의 지금 자리와, 맞추지 않을 때 갈 자리(월드 cm)다.
    Vec3d current{};
    Vec3d desired{};
    // 움직이는 것들을 감싼 상자다.
    LevelSnapBox moved;
};

// 메시 하나의 정점이다(메시 공간 cm).
struct LevelSnapVertices {
    explicit LevelSnapVertices(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator) {
    }

    // 메시 객체다. 스플라인 메시는 컴포넌트마다 모양이 달라 컴포넌트다.
    ObjectHandle key{};
    Array<Vec3> positions;
    // 비었으면 법선을 모른다. 아니면 positions와 같은 수다.
    Array<Vec3> normals;
    Vec3d center{};
    double radius = 0.0;
    // 읽을 수 없는 메시다. 걸음마다 다시 읽지 않는다.
    bool isUnreadable = false;
};

// 끌던 것을 다른 메시의 정점에 맞춘다(Docs/Design/RocksStrata 42.11절 6 — UE FVertexSnappingImpl).
// 축과 평면 끌기는 이동 방향에서 가장 가까운 정점의 높이까지, 화면 끌기는 커서에서 가장 가까운
// 앞면 정점으로 옮긴다. 맞춘 Actor의 정점을 점으로 보이고, 놓거나 다른 Actor로 바뀌면 잠깐 동안
// 줄이며 지운다.
//
// 메시의 정점은 끌기 하나 동안 읽어 둔다. 스킨 메시는 기본 자세의 정점이다(UE와 같다). 정점을
// 읽을 수 없는 컴포넌트는 Actor의 자리를 점 하나로 본다.
//
// 사용 예:
//   LevelViewportVertexSnap snap(allocator);
//   const Vec3d location = snap.Snap(world, projection, drag, sceneSnap);
//   snap.Append(world, projection, out);     // 그릴 때마다
//   snap.End();                              // 놓을 때
//   snap.Advance(seconds);                   // IsFading()인 동안 프레임마다
//
// 스레드: World의 게임 스레드 전용이다.
class LevelViewportVertexSnap final {
public:
    explicit LevelViewportVertexSnap(Allocator& allocator) noexcept;
    ~LevelViewportVertexSnap() noexcept;

    LevelViewportVertexSnap(const LevelViewportVertexSnap&) = delete;
    LevelViewportVertexSnap& operator=(const LevelViewportVertexSnap&) = delete;

    // drag를 정점에 맞춘 자리다. scene은 움직이는 것을 뺀 목록(Ignore)을 이미 가진 것이다. 둘레에
    // 맞출 Actor가 없으면 drag.desired이고, 있는데 정점까지 아직 멀면 drag.current다(그 걸음은
    // 움직이지 않는다).
    Vec3d Snap(World& world, const EditorViewportProjection& projection,
               const LevelVertexDrag& drag, LevelViewportSceneSnap& scene) noexcept;
    // 끌기가 끝났다. 보이던 점은 줄기 시작하고 읽어 둔 정점을 버린다.
    void End() noexcept;
    // 점과 읽어 둔 정점을 바로 모두 버린다(World를 놓는다).
    void Clear() noexcept;

    // 점이 줄어드는 중인지다.
    bool IsFading() const noexcept {
        return !fading_.IsEmpty();
    }

    // 점을 seconds만큼 줄인다.
    void Advance(double seconds) noexcept;
    // 보이는 점을 더한다. 오류: 할당 실패.
    Result<void> Append(World& world, const EditorViewportProjection& projection,
                        SceneViewElements& out) noexcept;

    // 점을 보이는 Actor다(없으면 null — 시험).
    ObjectHandle Shown() const noexcept {
        return shown_.actor;
    }

private:
    struct ShownActor {
        ObjectHandle actor{};
        // 인스턴스가 많은 컴포넌트는 이 상자에 닿는 것만 그린다.
        LevelSnapBox area;
        double elapsed = 0.0;
    };
    struct Candidate {
        ObjectHandle actor{};
        // 정점을 이 안에서만 찾는다(비었으면 모두).
        LevelSnapBox area;
    };

    // component의 메시 정점이다. 정점을 읽을 수 없으면 null이다.
    const LevelSnapVertices* ReadVertices(World& world, ObjectHandle component) noexcept;
    // component를 놓은 행렬들을 matrices_에 쓴다. 인스턴스는 area에 닿는 것만이다(비었으면 모두).
    void ReadPlacements(World& world, ObjectHandle component, const LevelSnapVertices& mesh,
                        const LevelSnapBox& area) noexcept;
    // actor의 점마다 visit(position, normal)을 부른다. 법선을 모르면 0이다.
    template <class Visit>
    void VisitVertices(World& world, ObjectHandle actor, const LevelSnapBox& area,
                       const LevelViewportSceneSnap* scene, Visit&& visit) noexcept;
    // 맞출 수 있는 Actor를 candidates_에 모은다.
    void CollectCandidates(World& world, const EditorViewportProjection& projection,
                           const LevelVertexDrag& drag, LevelViewportSceneSnap& scene) noexcept;
    void Show(const ShownActor& next) noexcept;
    Result<void> AppendPoints(World& world, const ShownActor& shown, float size,
                              SceneViewElements& out) noexcept;
    void ReportOnce(ErrorCode error) noexcept;

    Allocator& allocator_;
    Array<LevelSnapVertices> meshes_;
    Array<Mat4d> matrices_;
    Array<Candidate> candidates_;
    ShownActor shown_;
    Array<ShownActor> fading_;
    bool reported_ = false;
};

} // namespace rocks::editor
