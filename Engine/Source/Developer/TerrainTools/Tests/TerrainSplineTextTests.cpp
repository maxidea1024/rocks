// spline 사본과 클립보드 글 시험이다(Docs/Design/Terrain 8.12.6절, 8.12.8절 — 에디터 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineText.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_spline_text_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;

namespace {

TerrainSplinePointValues TextPoint(double x, double y) noexcept {
    TerrainSplinePointValues values;
    values.location = Vec3d(x, y, 0.0);
    return values;
}

TerrainSplineSegmentValues TextSegment(uint32 start, uint32 end) noexcept {
    TerrainSplineSegmentValues values;
    values.startPoint = start;
    values.endPoint = end;
    return values;
}

// 점 넷과 이음 0-1, 1-2, 2-3이다.
bool TextAddChain(TerrainSplineEdit& edit) noexcept {
    for (uint32 point = 0; point < 4; ++point) {
        if (!edit.AddPoint(TextPoint(point * 10.0, 0.0))) {
            return false;
        }
    }

    for (uint32 point = 0; point < 3; ++point) {
        if (!edit.Join(point, point + 1)) {
            return false;
        }
    }

    return true;
}

ErrorCode TextReadError(StringView text, NamePool& names) noexcept {
    usize dropped = 0;
    const auto read = TerrainSplineText::Read(text, names, dropped);
    return read ? ErrorCode::None : read.Error();
}

} // namespace

// 고른 것과 segment의 끝 점만 새 번호로 담는다. 되풀이와 없는 번호는 건너뛴다.
TEST(Terrain_SplineEditCopiesPart) {
    OpsScene scene;
    REQUIRE(scene.ready);
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    REQUIRE(TextAddChain(edit));
    const uint32 points[] = {3, 9, 3};
    const uint32 segments[] = {1, 1, 9};
    TerrainSplineNetwork copied;
    REQUIRE(copied.points.TryPushBack(TextPoint(99.0, 99.0))); // 먼저 비운다
    REQUIRE(edit.CopyPart(points, segments, copied));
    REQUIRE(copied.points.Size() == 3 && copied.segments.Size() == 1);
    CHECK(copied.points[0] == edit.Network().points[3]);
    CHECK(copied.points[1] == edit.Network().points[1]);
    CHECK(copied.points[2] == edit.Network().points[2]);
    CHECK(copied.segments[0].startPoint == 1 && copied.segments[0].endPoint == 2);
    CHECK(copied.segments[0].startTangentLength == edit.Network().segments[1].startTangentLength);
    // 두 끝을 골라도 고르지 않은 segment는 담지 않는다.
    const uint32 ends[] = {0, 1};
    REQUIRE(edit.CopyPart(ends, {}, copied));
    CHECK(copied.points.Size() == 2 && copied.segments.IsEmpty());
}

// 두 끝이 같은 점인 손상된 segment는 담지 않는다. 담으면 함께 고른 것을 모두 더하지 못한다.
TEST(Terrain_SplineEditCopySkipsBroken) {
    OpsScene scene;
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    World& world = scene.GetWorld();
    auto made = TerrainSplineEdit::Open(world, scene.owner);
    REQUIRE(made && TextAddChain(made.Value()) && made.Value().Apply(sink));
    auto written = TerrainSplineEdit::Open(world, scene.owner);
    REQUIRE(written);
    const ObjectHandle first = written.Value().PointAt(0);
    const ObjectHandle broken = written.Value().SegmentAt(0);
    REQUIRE(world.With<TerrainSplineSegment>(broken, [&](TerrainSplineSegment& segment) noexcept {
        return world.Objects().SetReference(world.Access(), broken, segment.end.point, first);
    }));

    auto opened = TerrainSplineEdit::Open(world, scene.owner);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const uint32 segments[] = {0, 1};
    TerrainSplineNetwork copied;
    REQUIRE(edit.CopyPart({}, segments, copied));
    CHECK(copied.points.Size() == 2 && copied.segments.Size() == 1);
    CHECK(edit.AddNetwork(copied));
}

// 더한 것은 목록 뒤에 있고, 이어서 고치고 World에 쓸 수 있다.
TEST(Terrain_SplineEditAddsNetwork) {
    OpsScene scene;
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner);
    REQUIRE(opened && TextAddChain(opened.Value()));
    TerrainSplineEdit& edit = opened.Value();
    TerrainSplineNetwork copied;
    const uint32 middle[] = {1};
    REQUIRE(edit.CopyPart({}, middle, copied));
    REQUIRE(edit.AddNetwork(copied));
    REQUIRE(edit.Network().points.Size() == 6 && edit.Network().segments.Size() == 4);
    CHECK(edit.Network().segments[3].startPoint == 4 && edit.Network().segments[3].endPoint == 5);
    CHECK(edit.PointAt(4).IsNull() && edit.SegmentAt(3).IsNull());
    CHECK(edit.CheckJoin(4, 5) == TerrainSplineJoinRefusal::AlreadyJoined);
    CHECK(edit.CheckJoin(3, 4) == TerrainSplineJoinRefusal::None);

    // 잘못된 것이 하나라도 있으면 아무것도 더하지 않는다.
    TerrainSplineNetwork bad;
    REQUIRE(bad.points.TryPushBack(TextPoint(0.0, 0.0)));
    REQUIRE(bad.points.TryPushBack(TextPoint(5.0, 0.0)));
    REQUIRE(bad.segments.TryPushBack(TextSegment(0, 2)));
    CHECK(edit.AddNetwork(bad).Error() == ErrorCode::InvalidArgument);
    bad.segments[0] = TextSegment(1, 1);
    CHECK(edit.AddNetwork(bad).Error() == ErrorCode::InvalidArgument);
    bad.segments[0] = TextSegment(0, 1);
    bad.segments[0].endTangentLength = platform::PlatformMath::QuietNaN<float>();
    CHECK(edit.AddNetwork(bad).Error() == ErrorCode::InvalidArgument);
    bad.segments[0].endTangentLength = 0.0f;
    bad.points[1].width = 0.0f;
    CHECK(edit.AddNetwork(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(edit.Network().points.Size() == 6 && edit.Network().segments.Size() == 4);

    const auto applied = edit.Apply(sink);
    REQUIRE(applied);
    CHECK(applied.Value());
    auto again = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner);
    REQUIRE(again);
    CHECK(again.Value().Network().IsSame(edit.Network()));
}

// 쓴 글을 읽으면 같은 값이다.
TEST(TerrainTools_SplineTextRoundTrip) {
    NamePool names(TerrainAllocator());
    const auto road = names.TryIntern("Road \"A\"");
    REQUIRE(road);
    TerrainSplineNetwork network;
    TerrainSplinePointValues point = TextPoint(0.1, -123456.789);
    point.location.z = 1.0 / 3.0;
    point.rotation = Rotator<double>(10.5, -170.25, 1.0 / 7.0);
    point.width = 0.1f;
    point.layerWidthRatio = 1.5f;
    point.sideFalloff = 12.25f;
    point.leftSideFalloffFactor = 0.2f;
    point.rightSideFalloffFactor = 0.3f;
    point.leftSideLayerFalloffFactor = 0.4f;
    point.rightSideLayerFalloffFactor = 0.6f;
    point.endFalloff = 7.0f;
    REQUIRE(network.points.TryPushBack(point));
    REQUIRE(network.points.TryPushBack(TextPoint(50.0, 60.0)));
    TerrainSplineSegmentValues segment = TextSegment(1, 0);
    segment.startTangentLength = 1.0f / 3.0f;
    segment.endTangentLength = -20.0f;
    segment.layerName = road.Value();
    segment.raisesTerrain = !segment.raisesTerrain;
    segment.lowersTerrain = !segment.lowersTerrain;
    REQUIRE(network.segments.TryPushBack(segment));

    const auto text = TerrainSplineText::Write(network, names);
    REQUIRE(text);
    CHECK(TerrainSplineText::IsSplineText(text.Value().View()));
    usize dropped = 9;
    const auto read = TerrainSplineText::Read(text.Value().View(), names, dropped);
    REQUIRE(read);
    CHECK(dropped == 0);
    CHECK(read.Value().IsSame(network));

    // 빈 것도 글이다.
    const auto empty = TerrainSplineText::Write(TerrainSplineNetwork(), names);
    REQUIRE(empty);
    CHECK(empty.Value().View() == "{\"terrainSplines\":1,\"points\":[],\"segments\":[]}");
}

// 사람이 고친 글: 공백, 빠진 키, 순서가 다른 키, 버리는 segment다.
TEST(TerrainTools_SplineTextReadsEdited) {
    NamePool names(TerrainAllocator());
    const StringView text =
        "\n { \"terrainSplines\" : 1,\n"
        " \"segments\": [{\"end\": 1, \"start\": 0}, {\"start\": 1, \"end\": 0},"
        " {\"start\": 0, \"end\": 7}, {\"start\": 1, \"end\": 1}, {},"
        " {\"start\": 0, \"end\": 99999999999}],\n"
        " \"points\": [{\"location\": [1, 2, 3]}, {\"width\": 5e2}] }\n";
    CHECK(TerrainSplineText::IsSplineText(text));
    usize dropped = 0;
    const auto read = TerrainSplineText::Read(text, names, dropped);
    REQUIRE(read);
    CHECK(dropped == 5);
    const TerrainSplineNetwork& network = read.Value();
    REQUIRE(network.points.Size() == 2 && network.segments.Size() == 1);
    TerrainSplinePointValues first = TextPoint(1.0, 2.0);
    first.location.z = 3.0;
    CHECK(network.points[0] == first);
    TerrainSplinePointValues second;
    second.width = 500.0f;
    CHECK(network.points[1] == second);
    CHECK(network.segments[0] == TextSegment(0, 1));

    const auto none = TerrainSplineText::Read("{\"terrainSplines\":1}", names, dropped);
    REQUIRE(none);
    CHECK(dropped == 0 && none.Value().points.IsEmpty() && none.Value().segments.IsEmpty());
}

// 다른 글과 잘못된 값을 가려낸다.
TEST(TerrainTools_SplineTextRefusesOthers) {
    NamePool names(TerrainAllocator());
    for (const StringView other :
         {StringView(""), StringView("{"), StringView("Hello"), StringView("[1]"),
          StringView("{\"points\":[],\"terrainSplines\":1}"),
          StringView("{\"terrainRegion\":1}")}) {
        CHECK(!TerrainSplineText::IsSplineText(other));
    }

    for (const StringView head :
         {StringView("[]"), StringView("{}"), StringView("{\"points\":[]}"),
          StringView("{\"terrainSplines\":2}"), StringView("{\"terrainSplines\":\"1\"}"),
          StringView("{\"terrainSplines\":1,\"more\":[]}"),
          StringView("{\"terrainSplines\":1,\"points\":{}}"),
          StringView("{\"terrainSplines\":1")}) {
        CHECK(TextReadError(head, names) == ErrorCode::CorruptData);
    }

    for (const StringView point :
         {StringView("1"), StringView("{\"size\":1}"), StringView("{\"location\":[1,2]}"),
          StringView("{\"location\":[1,2,\"3\"]}"), StringView("{\"rotation\":0}"),
          StringView("{\"width\":\"10\"}"), StringView("{\"width\":0}"),
          StringView("{\"width\":1e60}")}) {
        StringBuilder<> text(TerrainAllocator());
        REQUIRE(text.TryAppendFormat("{{\"terrainSplines\":1,\"points\":[{}]}}", point));
        CHECK(TextReadError(text.View(), names) == ErrorCode::CorruptData);
    }

    for (const StringView segment :
         {StringView("[]"), StringView("{\"start\":-1}"), StringView("{\"start\":0.5}"),
          StringView("{\"layerName\":3}"), StringView("{\"raisesTerrain\":1}"),
          StringView("{\"startTangentLength\":true}"), StringView("{\"mesh\":\"A\"}")}) {
        StringBuilder<> text(TerrainAllocator());
        REQUIRE(text.TryAppendFormat("{{\"terrainSplines\":1,\"segments\":[{}]}}", segment));
        CHECK(TextReadError(text.View(), names) == ErrorCode::CorruptData);
    }
}

// 글로 만들 수 없는 network다.
TEST(TerrainTools_SplineTextRefusesBadNetwork) {
    NamePool names(TerrainAllocator());
    TerrainSplineNetwork network;
    REQUIRE(network.points.TryPushBack(TextPoint(0.0, 0.0)));
    REQUIRE(network.segments.TryPushBack(TextSegment(0, 1)));
    CHECK(TerrainSplineText::Write(network, names).Error() == ErrorCode::InvalidArgument);
    network.segments.Clear();
    network.points[0].isMissing = true;
    CHECK(TerrainSplineText::Write(network, names).Error() == ErrorCode::InvalidArgument);
    network.points[0] = TextPoint(platform::PlatformMath::QuietNaN<double>(), 0.0);
    CHECK(!TerrainSplineText::Write(network, names));
}

} // namespace rocks::test::terrain_spline_text_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
