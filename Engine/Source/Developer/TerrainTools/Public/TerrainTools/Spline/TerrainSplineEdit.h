#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineSegmentValues.h>
#include <TerrainTools/Spline/TerrainSplineJoinRefusal.h>

namespace rocks {

class TerrainChangeSink;
class TerrainSplineMeshSource;
class World;

// 한 지형의 spline을 고치는 묶음이다(Docs/Design/Terrain 8.12.4절 — UE
// FEdModeTool_LandscapeSplines의 조작과 ULandscapeSplineControlPoint, ULandscapeSplineSegment의
// 자동 회전). 연 때의 값을 복사해 두고 그 사본을 고친다. Apply가 달라진 것만 한 번에 World에 쓴다.
// 그 전에는 World가 바뀌지 않으므로 버려도 남는 것이 없다.
//
// 점과 segment는 번호로 가리킨다. 처음의 번호는 TerrainSplinesComponent의 목록과 같다. 지운 점은
// 자리가 남고 Network()에서 isMissing이다. 지운 segment도 자리가 남고 두 끝이 NoPoint다. 그래서
// 번호는 바뀌지 않는데, Split만은 새 segment를 바로 뒤에 넣어 그 뒤 segment의 번호를 하나씩 미룬다.
//
// 사용 예(고른 점에서 새 점까지 잇는다):
//   auto opened = TerrainSplineEdit::Open(world, terrain, &meshes);
//   TerrainSplineEdit& edit = opened.Value();
//   auto point = edit.AddPoint(values);
//   if (auto joined = edit.Join(selected, point.Value()); !joined) { ... }
//   edit.AutoRotate(point.Value(), false);
//   auto applied = edit.Apply(sink);                         // Transaction은 부르는 쪽이 연다
//   const ObjectHandle made = edit.PointAt(point.Value());   // 방금 만든 객체
//
// 수명: World와 메시를 묻는 곳보다 짧게 산다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainSplineEdit {
public:
    // 지형 주인 terrain의 spline을 읽는다. spline component가 아직 없으면 빈 것이고, Apply가 처음
    // 점을 쓸 때 만든다. meshes는 점 메시의 socket을 묻는 곳이다(8.13.3절). null이면 새 segment를
    // socket에 붙이지 않고, 있던 연결도 다시 고르지 않는다. 오류: 지형 주인이 아님 TypeMismatch 등
    // 빌리기의 오류, 할당 실패, component를 만들 수 없게 주인의 scale이 0이거나 유한하지 않음
    // InvalidArgument.
    static Result<TerrainSplineEdit> Open(World& world, ObjectHandle terrain,
                                          TerrainSplineMeshSource* meshes) noexcept;

    // 지금 값이다.
    const TerrainSplineNetwork& Network() const noexcept {
        return network_;
    }

    // spline 좌표를 World로 옮기는 행렬이다. component가 없으면 만들 자리의 것이다.
    const Mat4d& ComponentToWorld() const noexcept {
        return componentToWorld_;
    }

    // 객체의 번호다. 없거나 지웠으면 TerrainSplineSegmentValues::NoPoint와 같은 값(NoIndex)이다.
    uint32 FindPoint(ObjectHandle point) const noexcept;
    uint32 FindSegment(ObjectHandle segment) const noexcept;

    // 번호의 객체다. 지웠거나 아직 만들지 않았으면(Apply 전의 새 점) null이다.
    ObjectHandle PointAt(uint32 point) const noexcept;
    ObjectHandle SegmentAt(uint32 segment) const noexcept;

    bool HasPoint(uint32 point) const noexcept;

    // 지우지 않은 segment인지다. 한쪽 점이 없는 손상된 segment도 참이다.
    bool HasSegment(uint32 segment) const noexcept;

    // point의 첫 연결이다: 이어진 segment 가운데 목록의 첫째다. 없으면 NoIndex다.
    uint32 FirstSegment(uint32 point) const noexcept;

    // 점을 더하고 번호를 준다. 오류: InvalidArgument(TerrainSplinePoint::IsValid가 아닌 값), 할당
    // 실패.
    Result<uint32> AddPoint(const TerrainSplinePointValues& values) noexcept;

    // 점의 값을 바꾼다. 오류: NotFound(없는 점), InvalidArgument(범위 밖의 값).
    Result<void> SetPoint(uint32 point, const TerrainSplinePointValues& values) noexcept;

    // segment의 접선 길이, socket, 옵션을 바꾼다. 끝 점은 바꾸지 않는다. 오류: NotFound(없는
    // segment), InvalidArgument(유한하지 않은 값).
    Result<void> SetSegment(uint32 segment, const TerrainSplineSegmentValues& values) noexcept;

    // start에서 end로 가는 segment를 만들 수 있는지다.
    TerrainSplineJoinRefusal CheckJoin(uint32 start, uint32 end) const noexcept;

    // 두 점을 잇고 segment의 번호를 준다. 메시가 있는 점에서는 상대 점을 향한 가장 좋은 socket에
    // 붙는다. 접선 길이는 두 연결 자리의 거리고 socket이 없는 끝은 이웃 쪽을 향하게 부호를 고른다.
    // 옵션과 메시 목록은 start의 첫 segment에서, 없으면 end의 첫 segment에서 복사한다. 점은 돌리지
    // 않는다. 오류: InvalidArgument(CheckJoin이 거부, 거리가 유한하지 않음), 할당 실패.
    Result<uint32> Join(uint32 start, uint32 end) noexcept;

    // point를 지우면서 두 이웃을 이을 수 있는지다. 서로 다른 segment 정확히 둘로 두 이웃에
    // 이어지고, 그 이웃이 서로 다르고 아직 이어지지 않았을 때 참이다.
    bool CanJoinNeighbors(uint32 point) const noexcept;

    // 점과 거기 이어진 segment를 지운다. isJoining이고 CanJoinNeighbors면 첫 segment를 남겨 둘째
    // segment의 먼 쪽 점에 잇는다(접선 길이와 socket도 그쪽 것). deletesLooseEnds면 지운 segment
    // 끝에 홀로 남은 이웃도 지운다. 없는 점이면 NotFound다.
    Result<void> DeletePoint(uint32 point, bool isJoining, bool deletesLooseEnds) noexcept;

    // segment를 지운다. deletesLooseEnds면 홀로 남은 끝 점도 지운다. 없는 segment면 NotFound다.
    Result<void> DeleteSegment(uint32 segment, bool deletesLooseEnds) noexcept;

    // segment에서 location(spline 좌표)에 가장 가까운 자리에 점을 넣어 둘로 나누고 그 점의 번호를
    // 준다. 모양은 거의 그대로다. 새 점에는 메시가 없고, 두 segment가 메시 목록과 옵션을 갖는다. 새
    // segment는 segment + 1이고 그 뒤의 번호는 하나씩 밀린다. 오류: NotFound(없는 segment),
    // InvalidArgument(없는 끝 점, 유한하지 않은 값), 할당 실패.
    Result<uint32> Split(uint32 segment, const Vec3d& location) noexcept;

    // 시작과 끝을 바꾼다. 없는 segment면 아무것도 하지 않는다.
    void Flip(uint32 segment) noexcept;

    // 이웃을 향하게 point를 돌린다. isForward면 segment가 정확히 둘일 때 앞뒤 방향의 가운데로
    // 맞추고 이어진 segment의 접선 부호를 다시 고른다. 이어진 것이 없거나 없는 점이면 그대로다.
    void AutoRotate(uint32 point, bool isForward) noexcept;

    // 이웃의 반대로 나가는 접선 길이의 부호를 바꾼다. 없는 segment면 아무것도 하지 않는다.
    void AutoFlipTangents(uint32 segment) noexcept;

    // point에 이어진 끝들이 붙을 socket을 다시 고른다. isAll이면 모두, 아니면 지금 메시에 없는
    // 것만이다. 다시 고른 끝은 접선 길이를 양수로 하고, socket이 없으면 이웃을 향하게 부호를
    // 고른다. 도구는 점을 옮기거나 돌린 뒤 모두로 부른다. 메시를 읽지 못했거나 묻는 곳이 없으면
    // 그대로다. 오류: NotFound(없는 점), 할당 실패.
    Result<void> SetConnections(uint32 point, bool isAll) noexcept;

    // --- 통째로 복사하고 더하기

    // points와 segments를 out에 복사한다(먼저 비운다). segment의 두 끝 점도 함께 든다. 번호는 out의
    // 것으로 바뀐다: 점은 points의 순서대로고, 끝 점은 그 뒤다. 없는 번호와 되풀이, AddNetwork가
    // 받지 않는 손상된 것(범위 밖이거나 유한하지 않은 값, 두 끝이 서로 다른 점이 아닌 segment)은
    // 건너뛴다. 결과는 건너뛴 손상된 것의 수다. 오류: 할당 실패.
    //
    // 사용 예(다른 지형에 옮긴다):
    //   TerrainSplineNetwork copied;
    //   if (from.CopyPart(points, segments, copied)) { (void)to.AddNetwork(copied); }
    Result<usize> CopyPart(Span<const uint32> points, Span<const uint32> segments,
                           TerrainSplineNetwork& out) const noexcept;

    // network의 점과 segment를 목록 뒤에 더한다. 새 번호는 부르기 전 Network()의 점 수와 segment
    // 수부터다. 메시에 붙은 끝은 SetConnections(point, false)처럼 메시의 지금 socket에 맞춘다(적힌
    // 자리는 복사했을 때의 것이다). 오류(아무것도 더하지 않는다): InvalidArgument(없는 점, 범위
    // 밖이거나 유한하지 않은 값, 두 끝이 network의 서로 다른 점이 아닌 segment), 할당 실패.
    Result<void> AddNetwork(const TerrainSplineNetwork& network) noexcept;

    // 이 지형에 spline component가 아직 없으면 만들 자리를 from의 component와 World에서 같게
    // 정한다(ComponentToWorld도 그것이 된다). 그래서 from의 값을 바꾸지 않고 더해도 World의 자리와
    // 폭이 같다. from에 component가 없으면 그대로다. Apply까지 from의 component를 지우지 않는다.
    // 오류: InvalidArgument(이 지형에 이미 component가 있다, 어느 쪽의 scale이 0이거나 유한하지
    // 않다), 빌리기의 오류.
    //
    // 사용 예(지형을 새로 만들며 spline을 옮긴다):
    //   if (to.PlaceLike(from) && from.CopyPart(points, segments, copied)) {
    //       (void)to.AddNetwork(copied);
    //   }
    Result<void> PlaceLike(const TerrainSplineEdit& from) noexcept;

    // 연 뒤로 달라진 것을 World에 쓰고, 무엇인가 바꿨는지 준다. 만들기와 지우기는 sink의 구조
    // 함수로, 값은 EditObjects(출처 Tool)로 하므로 에디터 sink와 열린 Transaction이면 모두
    // 기록된다. 끝나면 PointAt과 SegmentAt이 새 객체를 준다. 두 번 쓰지 않는다: 다시 고치려면 다시
    // 연다.
    //
    // 오류(모두 Error 로그): StaleHandle(연 뒤에 누가 spline을 바꿨다 — 아무것도 쓰지 않았다),
    // InvalidArgument(유한하지 않은 값 — 아무것도 쓰지 않았다), sink와 EditObjects의 오류. 뒤의
    // 오류면 먼저 쓴 값이 남아 있을 수 있고, 만든 객체는 있던 segment나 목록이 가리킬 수 있게 된
    // 뒤의 실패라면 남아 있다: 부르는 쪽이 Transaction을 취소한다.
    Result<bool> Apply(TerrainChangeSink& sink) noexcept;

    // 없는 번호다.
    static constexpr uint32 NoIndex = TerrainSplineSegmentValues::NoPoint;

private:
    friend class TerrainSplineEditWriter;

    TerrainSplineEdit(World& world, ObjectHandle terrain, TerrainSplineMeshSource* meshes) noexcept;

    // segment를 지운다. keptPoint는 홀로 남아도 지우지 않는 점이다(부르는 쪽이 지운다).
    Result<void> RemoveSegment(uint32 segment, bool deletesLooseEnds, uint32 keptPoint) noexcept;

    Result<void> RemovePoint(uint32 point) noexcept;

    World* world_;
    // null일 수 있다.
    TerrainSplineMeshSource* meshes_;
    ObjectHandle terrain_;
    ObjectHandle component_;
    // component를 만들 때 자리를 따를, 다른 지형의 component다. null이면 처음 자리다.
    ObjectHandle placedLike_;
    Mat4d componentToWorld_;
    TerrainSplineNetwork network_;
    // network_의 점과 segment의 객체다. 새 것과 지운 것은 null이다.
    Array<ObjectHandle> points_;
    Array<ObjectHandle> segments_;
    // 열 때의 값과 목록이다. Apply가 달라진 것과, 그사이 World가 바뀌었는지를 이것으로 안다.
    TerrainSplineNetwork original_;
    Array<ObjectHandle> originalPoints_;
    Array<ObjectHandle> originalSegments_;
    // network_의 segment가 original_의 몇째인지다. 새 segment는 NoIndex다.
    Array<uint32> segmentOrigins_;
    // 지운, World에 있는 객체다.
    Array<ObjectHandle> removed_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
