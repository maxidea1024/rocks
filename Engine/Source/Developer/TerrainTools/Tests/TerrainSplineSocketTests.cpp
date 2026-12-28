// spline 끝이 붙을 socket의 시험이다(Docs/Design/Terrain 8.13.3절, 8.13.9절 — 에디터 데이터
// 빌드): 점수를 UE 식의 참조와 대조, 동점, 조작마다의 socket, 다시 고르기, 메시를 뗀 점의 접선,
// 읽지 못한 메시, World에 쓰고 다시 읽기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Spline/TerrainSplineSockets.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_spline_socket_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr double SocketTolerance = 1.0e-3;
constexpr double SocketReach = 10.0;

TerrainSplinePointValues SocketPoint(double x, double y, const AssetId& mesh = {}) noexcept {
    TerrainSplinePointValues values;
    values.location = Vec3d(x, y, 0.0);
    CHECK(mesh.IsNull() || SetSplineTestMesh(values, mesh));
    return values;
}

// 네 방향으로 나가는 교차로와 그것을 쓰는 지형이다.
struct SocketScene {
    SocketScene() noexcept {
        if (!scene.ready) {
            return;
        }

        east = scene.fixture.Intern("East");
        north = scene.fixture.Intern("North");
        west = scene.fixture.Intern("West");
        south = scene.fixture.Intern("South");
        ready = SetCrossing(SocketReach);
    }

    // 가운데에서 distance만큼 떨어진 네 socket으로 바꾼다. 남쪽은 뺄 수 있다.
    bool SetCrossing(double distance, bool hasSouth = true) noexcept {
        TerrainSplineMeshInfo info;
        const TerrainSplineSocket sockets[] = {
            SplineTestSocket(east, Vec3d(distance, 0.0, 0.0), 0.0),
            SplineTestSocket(north, Vec3d(0.0, distance, 0.0), 90.0),
            SplineTestSocket(west, Vec3d(-distance, 0.0, 0.0), 180.0),
            SplineTestSocket(south, Vec3d(0.0, -distance, 0.0), -90.0)};
        for (const TerrainSplineSocket& socket : sockets) {
            if ((hasSouth || !(socket.name == south)) && !info.sockets.TryPushBack(socket)) {
                return false;
            }
        }

        return meshes.Set(SplineCrossing, Move(info));
    }

    Result<TerrainSplineEdit> Open() noexcept {
        return TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, &meshes);
    }

    OpsScene scene;
    TerrainFakeSplineMeshes meshes;
    Name east;
    Name north;
    Name west;
    Name south;
    bool ready = false;
};

// points의 점을 모두 더하고 차례로 잇는다.
bool SocketAddChain(TerrainSplineEdit& edit, Span<const TerrainSplinePointValues> points) noexcept {
    for (uint32 index = 0; index < points.Size(); ++index) {
        if (!edit.AddPoint(points[index]) || (index > 0 && !edit.Join(index - 1, index))) {
            return false;
        }
    }

    return true;
}

bool SocketTangents(const TerrainSplineSegmentValues& segment, double start, double end) noexcept {
    return math::Abs(static_cast<double>(segment.startTangentLength) - start) <= SocketTolerance &&
           math::Abs(static_cast<double>(segment.endTangentLength) - end) <= SocketTolerance;
}

} // namespace

// 무작위 메시와 점에서 UE 점수가 가장 큰 socket을 고른다.
TEST(Terrain_SplineBestSocketMatchesReference) {
    OpsScene scene;
    REQUIRE(scene.ready);
    constexpr usize Sockets = 5;
    const char* const texts[Sockets] = {"A", "B", "C", "D", "E"};
    RandomStream random(0xbe57);
    for (int32 round = 0; round < 200; ++round) {
        TerrainSplinePointValues point = SocketPoint(0.0, 0.0, SplineCrossing);
        point.location = SplineRandomVector(random, 1000.0);
        point.rotation = SplineRandomRotation(random);
        point.meshScale = Vec3d(SplineRandomBetween(random, 0.5, 2.0), 1.0, 1.5);
        const Vec3d destination = SplineRandomVector(random, 1000.0);
        TerrainSplineMeshInfo info;
        usize best = Sockets;
        double bestScore = NumericLimits<double>::Lowest();
        double secondScore = bestScore;
        for (usize index = 0; index < Sockets; ++index) {
            const TerrainSplineSocket socket{scene.fixture.Intern(texts[index]),
                                             SplineRandomVector(random, 100.0),
                                             SplineRandomRotation(random)};
            REQUIRE(info.sockets.TryPushBack(socket));
            const Vec3d toDestination = destination - ReferenceSocketLocation(point, socket);
            const Vec3d forward = ReferenceSocketDirection(point, socket, Vec3d(1.0, 0.0, 0.0));
            const double score =
                ((destination - point.location).Length() - toDestination.Length()) *
                math::Abs(Dot(toDestination, forward));
            if (score > bestScore) {
                secondScore = bestScore;
                bestScore = score;
                best = index;
            } else {
                secondScore = math::Max(secondScore, score);
            }
        }

        // 각도를 거친 방향의 오차보다 가까운 점수는 가르지 않는다.
        if (bestScore - secondScore > 1.0) {
            CHECK(BestTerrainSplineSocket(point, info, destination) == info.sockets[best]);
        }
    }
}

// 점수가 같으면 앞의 것이다. socket이 없으면 이름이 비고, 이름이 빈 socket은 고르지 않는다.
TEST(Terrain_SplineBestSocketTies) {
    SocketScene scene;
    REQUIRE(scene.ready);
    const TerrainSplinePointValues point = SocketPoint(0.0, 0.0, SplineCrossing);
    const Vec3d destination(100.0, 0.0, 0.0);
    TerrainSplineMeshInfo info;
    CHECK(BestTerrainSplineSocket(point, info, destination).name.IsNone());
    const Vec3d at(SocketReach, 0.0, 0.0);
    REQUIRE(info.sockets.TryPushBack(SplineTestSocket(Name{}, at)));
    CHECK(BestTerrainSplineSocket(point, info, destination).name.IsNone());
    REQUIRE(info.sockets.TryPushBack(SplineTestSocket(scene.west, at)));
    REQUIRE(info.sockets.TryPushBack(SplineTestSocket(scene.east, at)));
    CHECK(BestTerrainSplineSocket(point, info, destination).name == scene.west);
    // 앞뒤는 가리지 않는다.
    info.sockets[1].rotation.yaw = 180.0;
    CHECK(BestTerrainSplineSocket(point, info, destination).name == scene.west);
}

// 잇기는 서로를 향한 socket을 고르고, 접선은 socket 사이의 거리다. 읽지 못한 메시의 끝은 점에
// 붙는다.
TEST(Terrain_SplineJoinPicksSockets) {
    SocketScene scene;
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const TerrainSplinePointValues points[] = {
        SocketPoint(0.0, 0.0, SplineCrossing), SocketPoint(100.0, 0.0, SplineCrossing),
        SocketPoint(100.0, 60.0), SocketPoint(200.0, 60.0, SplineBridge)};
    REQUIRE(SocketAddChain(edit, points));
    const Array<TerrainSplineSegmentValues>& segments = edit.Network().segments;
    CHECK(segments[0].startSocket == SplineTestSocket(scene.east, Vec3d(10.0, 0.0, 0.0), 0.0));
    CHECK(segments[0].endSocket == SplineTestSocket(scene.west, Vec3d(-10.0, 0.0, 0.0), 180.0));
    // socket은 밖을 보므로 두 접선이 모두 양수다.
    CHECK(SocketTangents(segments[0], 80.0, 80.0));
    CHECK(segments[1].startSocket.name == scene.north && segments[1].endSocket.name.IsNone());
    CHECK(SocketTangents(segments[1], 50.0, 50.0));
    CHECK(segments[2].startSocket.name.IsNone() && segments[2].endSocket.name.IsNone());
    CHECK(SocketTangents(segments[2], 100.0, -100.0));

    // 묻는 곳이 없으면 고르지 않는다.
    auto plain = TerrainSplineEdit::Open(scene.scene.GetWorld(), scene.scene.owner, nullptr);
    REQUIRE(plain && SocketAddChain(plain.Value(), points));
    CHECK(plain.Value().Network().segments[0].startSocket.name.IsNone());
    CHECK(plain.Value().SetConnections(0, true));
    CHECK(plain.Value().Network().segments[0].startSocket.name.IsNone());
}

// 나누기는 바깥 끝의 socket을, 뒤집기와 잇는 지우기는 연결을 통째로 옮긴다. 메시 목록은 나눈
// 둘에 모두 있다.
TEST(Terrain_SplineEditKeepsSockets) {
    SocketScene scene;
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const TerrainSplinePointValues points[] = {SocketPoint(0.0, 0.0, SplineCrossing),
                                               SocketPoint(100.0, 0.0, SplineCrossing)};
    REQUIRE(SocketAddChain(edit, points));
    TerrainSplineSegmentMeshes meshes;
    TerrainSplineSegmentMesh road(TerrainAllocator());
    REQUIRE(road.mesh.TryAssign(SplineBridge, StringView()));
    REQUIRE(meshes.meshes.TryPushBack(Move(road)));
    auto shared = TerrainSplineShared<TerrainSplineSegmentMeshes>::Make(Move(meshes));
    REQUIRE(shared);
    TerrainSplineSegmentValues options = edit.Network().segments[0];
    options.meshes = shared.Value();
    options.randomSeed = 77;
    REQUIRE(edit.SetSegment(0, options));

    const auto split = edit.Split(0, Vec3d(50.0, 0.0, 0.0));
    REQUIRE(split && split.Value() == 2);
    const Array<TerrainSplineSegmentValues>& segments = edit.Network().segments;
    REQUIRE(segments.Size() == 2);
    CHECK(!edit.Network().points[2].HasMesh());
    CHECK((edit.Network().points[2].location - Vec3d(50.0, 0.0, 0.0)).Length() < SocketTolerance);
    CHECK(segments[0].startSocket.name == scene.east && segments[0].endSocket.name.IsNone());
    CHECK(segments[1].startSocket.name.IsNone() && segments[1].endSocket.name == scene.west);
    CHECK(segments[0].meshes == shared.Value() && segments[1].meshes == shared.Value());
    // 앞의 것은 고른 메시가 그대로고 새것은 자기 난수를 갖는다.
    CHECK(segments[0].randomSeed == 77 && segments[1].randomSeed == 0);

    edit.Flip(0);
    CHECK(segments[0].endPoint == 0 && segments[0].endSocket.name == scene.east);
    CHECK(segments[0].startPoint == 2 && segments[0].startSocket.name.IsNone());
    REQUIRE(edit.DeletePoint(2, true, false));
    CHECK(edit.HasSegment(0) && !edit.HasSegment(1));
    CHECK(segments[0].startPoint == 1 && segments[0].startSocket.name == scene.west);
    CHECK(segments[0].endPoint == 0 && segments[0].endSocket.name == scene.east);
    CHECK(segments[0].meshes == shared.Value());
}

// 옮긴 점의 연결을 모두 다시 고른다. 없어진 이름만 고를 때는 남은 것의 자리만 새로 적는다.
TEST(Terrain_SplineSetConnections) {
    SocketScene scene;
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const TerrainSplinePointValues points[] = {SocketPoint(0.0, 0.0, SplineCrossing),
                                               SocketPoint(100.0, 0.0), SocketPoint(0.0, -80.0)};
    REQUIRE(SocketAddChain(edit, points));
    REQUIRE(edit.Join(0, 2));
    const Array<TerrainSplineSegmentValues>& segments = edit.Network().segments;
    REQUIRE(segments[0].startSocket.name == scene.east);
    REQUIRE(segments[2].startSocket.name == scene.south);

    // 메시의 socket이 바깥으로 옮겨졌다.
    REQUIRE(scene.SetCrossing(20.0));
    REQUIRE(edit.SetConnections(0, false));
    CHECK(segments[0].startSocket == SplineTestSocket(scene.east, Vec3d(20.0, 0.0, 0.0), 0.0));
    CHECK(SocketTangents(segments[0], 90.0, -90.0));

    // 남쪽 socket이 없어졌다. 남은 셋 가운데 고르고 다른 끝은 그대로다.
    REQUIRE(scene.SetCrossing(20.0, false));
    REQUIRE(edit.SetConnections(0, false));
    CHECK(segments[0].startSocket.name == scene.east);
    const Name picked = segments[2].startSocket.name;
    CHECK(!picked.IsNone() && !(picked == scene.south));

    // 점을 (100, 0)의 동쪽으로 옮겼다. 그대로 있는 이름도 모두일 때만 다시 고른다.
    REQUIRE(scene.SetCrossing(20.0));
    TerrainSplinePointValues moved = edit.Network().points[0];
    moved.location = Vec3d(300.0, 0.0, 0.0);
    REQUIRE(edit.SetPoint(0, moved));
    REQUIRE(edit.SetConnections(0, false));
    CHECK(segments[0].startSocket.name == scene.east);
    REQUIRE(edit.SetConnections(0, true));
    CHECK(segments[0].startSocket.name == scene.west);
    CHECK(segments[0].startTangentLength > 0.0f);
    CHECK(edit.SetConnections(9, true).Error() == ErrorCode::NotFound);

    // 읽지 못한 메시의 연결은 그대로다.
    scene.meshes.Remove(SplineCrossing);
    const TerrainSplineSegmentValues before = segments[0];
    REQUIRE(edit.SetConnections(0, true));
    CHECK(segments[0] == before);

    // 메시를 떼면 점에 붙고, 접선은 이웃을 향한다: 점의 앞쪽이 이웃의 반대라 음수다.
    TerrainSplinePointValues bare = SocketPoint(300.0, 0.0);
    REQUIRE(edit.SetPoint(0, bare));
    REQUIRE(edit.SetConnections(0, false));
    CHECK(segments[0].startSocket == TerrainSplineSocket{});
    CHECK(segments[0].startTangentLength < 0.0f);
}

// 더한 network의 socket은 적힌 자리가 아니라 메시의 지금 자리다. 읽지 못하면 적힌 대로다.
TEST(Terrain_SplineAddNetworkFollowsMeshes) {
    SocketScene scene;
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const TerrainSplinePointValues points[] = {SocketPoint(0.0, 0.0, SplineCrossing),
                                               SocketPoint(100.0, 0.0)};
    REQUIRE(SocketAddChain(edit, points));
    TerrainSplineNetwork copied;
    REQUIRE(copied.TryCopyFrom(edit.Network()));
    REQUIRE(copied.segments[0].startSocket.name == scene.east);
    REQUIRE(scene.SetCrossing(20.0));
    REQUIRE(edit.AddNetwork(copied));
    const TerrainSplineSegmentValues& added = edit.Network().segments[1];
    CHECK(added.startSocket == SplineTestSocket(scene.east, Vec3d(20.0, 0.0, 0.0), 0.0));
    CHECK(added.startPoint == 2 && added.endPoint == 3);
    CHECK(added.startTangentLength == copied.segments[0].startTangentLength);

    // socket에서는 뒤로 나갈 수 없다.
    copied.segments[0].startTangentLength = -copied.segments[0].startTangentLength;
    REQUIRE(edit.AddNetwork(copied));
    CHECK(edit.Network().segments[2].startTangentLength == -copied.segments[0].startTangentLength);

    scene.meshes.Remove(SplineCrossing);
    REQUIRE(edit.AddNetwork(copied));
    CHECK(edit.Network().segments[3].startSocket == copied.segments[0].startSocket);
}

// 자동 회전은 socket의 앞쪽이 이웃을 보게 점을 돌리고, socket이 있는 접선은 뒤집지 않는다.
TEST(Terrain_SplineAutoRotateUsesSockets) {
    SocketScene scene;
    REQUIRE(scene.ready);
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const TerrainSplinePointValues points[] = {SocketPoint(0.0, 0.0, SplineCrossing),
                                               SocketPoint(0.0, 100.0)};
    REQUIRE(SocketAddChain(edit, points));
    REQUIRE(edit.Network().segments[0].startSocket.name == scene.north);
    // 북쪽 socket이 이미 이웃을 본다.
    edit.AutoRotate(0, false);
    CHECK(math::Abs(edit.Network().points[0].rotation.yaw) < SocketTolerance);

    TerrainSplineSegmentValues segment = edit.Network().segments[0];
    segment.startTangentLength = -segment.startTangentLength;
    REQUIRE(edit.SetSegment(0, segment));
    edit.AutoFlipTangents(0);
    CHECK(edit.Network().segments[0].startTangentLength == segment.startTangentLength);
}

// World에 쓰고 다시 읽으면 메시, socket, 설정이 모두 같다. 새 segment는 난수를 얻는다.
TEST(Terrain_SplineEditWritesMeshValues) {
    SocketScene scene;
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    TerrainSplinePointValues points[] = {SocketPoint(0.0, 0.0, SplineCrossing),
                                         SocketPoint(100.0, 0.0, SplineCrossing)};
    points[0].layerName = scene.scene.fixture.Intern("Grass");
    points[0].raisesTerrain = false;
    points[0].meshOffset = 3.0f;
    points[0].meshScale = Vec3d(1.0, 2.0, 3.0);
    REQUIRE(SocketAddChain(edit, points));
    auto applied = edit.Apply(sink);
    REQUIRE(applied);
    CHECK(applied.Value());
    CHECK(edit.Network().segments[0].randomSeed > 0);

    auto again = scene.Open();
    REQUIRE(again);
    TerrainSplineEdit& second = again.Value();
    CHECK(second.Network().IsSame(edit.Network()));
    CHECK(second.Network().points[0] == points[0]);
    CHECK(second.Network().segments[0].startSocket.name == scene.east);

    // 있는 객체를 고치는 길도 같은 값을 쓴다.
    TerrainSplinePointValues changed = points[0];
    REQUIRE(SetSplineTestMesh(changed, SplineBridge));
    changed.lowersTerrain = false;
    changed.meshOffset = -1.0f;
    REQUIRE(second.SetPoint(0, changed));
    TerrainSplineSegmentValues segment = second.Network().segments[0];
    segment.endSocket = TerrainSplineSocket{};
    segment.randomSeed = 5;
    REQUIRE(second.SetSegment(0, segment));
    applied = second.Apply(sink);
    REQUIRE(applied);
    CHECK(applied.Value());
    auto last = scene.Open();
    REQUIRE(last);
    CHECK(last.Value().Network().IsSame(second.Network()));
    CHECK(last.Value().Network().points[0] == changed);
    CHECK(last.Value().Network().segments[0].randomSeed == 5);
    applied = last.Value().Apply(sink);
    CHECK(applied && !applied.Value());
}

} // namespace rocks::test::terrain_spline_socket_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
