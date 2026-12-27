// Mirror의 시험이다(Docs/Design/Terrain 8.9.7절 — 에디터 데이터 빌드): 여덟 방식의 식, 선의 자리와
// 폭, World 적용(높이, weight, 구멍, 병합 예약, 되돌리기), 가운데가 아닌 선, 빈 칸, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/Sculpt/TerrainMirror.h>
#include <TerrainTools/World/TerrainMirrorOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "TerrainSculptTestSupport.h"
#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::mirror_tests_file {

using namespace terrain_sculpt;

namespace {

constexpr uint32 MirrorSeed = 11;
constexpr uint32 MirrorWholeRange = 65536;
constexpr int32 MirrorOperationCount = 8;
constexpr uint8 MirrorFull = 255;
// 반올림한 값과 실수의 차이다.
constexpr double MirrorTolerance = 0.51;

// 스펙의 테이블을 그대로 옮긴 참조 계산이다. last는 끝 정점이다. read(x, y)는 앞 값이다. 옮겨 올
// 정점이 지형 밖이면 clampsSource는 끝의 값을, 아니면 지금 값을 쓴다.
struct MirrorReference {
    int32 operation = 0;
    int32 line = 0;
    int32 width = 0;
    IntVec2 first;
    IntVec2 last;
    bool clampsSource = true;

    template <class Read>
    double At(int32 x, int32 y, Read&& read) const noexcept {
        const bool splitsX = operation % 4 < 2;
        const bool goesPositive = operation % 2 == 0;
        const bool rotates = operation >= 4;
        const int32 offset = (splitsX ? x : y) - line;
        const int32 distance = goesPositive ? offset : -offset;
        const double own = static_cast<double>(read(x, y));
        if (distance < -width) {
            return own;
        }

        int32 sourceX = splitsX ? 2 * line - x : (rotates ? first.x + last.x - x : x);
        int32 sourceY = splitsX ? (rotates ? first.y + last.y - y : y) : 2 * line - y;
        const int32 heldX = math::Clamp(sourceX, first.x, last.x);
        const int32 heldY = math::Clamp(sourceY, first.y, last.y);
        if (!clampsSource && (heldX != sourceX || heldY != sourceY)) {
            return own;
        }

        const double source = static_cast<double>(read(heldX, heldY));
        if (distance > width) {
            return source;
        }

        const double part = static_cast<double>(distance + width + 1) / (2.0 * width + 2.0);
        return own + (source - own) * (0.5 - 0.5 * math::Cos(math::Pi<double> * part));
    }
};

bool IsMirrorNear(double actual, double wanted) noexcept {
    return math::Abs(actual - wanted) <= MirrorTolerance;
}

TerrainMirrorValues MirrorSettings(TerrainMirrorOperation operation, int32 width) noexcept {
    TerrainMirrorValues values;
    values.operation = operation;
    values.smoothingWidth = width;
    return values;
}

struct MirrorScene : SculptScene {
    MirrorScene(int32 countX, int32 countY) noexcept
        : SculptScene(countX, countY, true), last(countX * PartsQuads, countY * PartsQuads) {
    }

    // 정점 사각형(끝을 넣는다)을 칠한다. 기록하지 않는다.
    bool Paint(const AssetId& layerInfo, IntVec2 min, IntVec2 max, uint8 weight) noexcept {
        Array<uint8> weights(TerrainAllocator());
        if (!weights.TryResize(static_cast<usize>(max.x - min.x + 1) *
                               static_cast<usize>(max.y - min.y + 1))) {
            return false;
        }

        for (uint8& value : weights) {
            value = weight;
        }

        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
        return edit &&
               edit.Value().Data().WriteWeights(base, layerInfo, {min, max}, weights.View()).IsOk();
    }

    // 빈 칸을 채워 읽은 base layer의 높이 전체다.
    bool ReadGrid(TerrainHeightGrid& out) noexcept {
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
        if (!edit) {
            return false;
        }

        auto heights = TerrainLayerHeights::Read(
            edit.Value(), base, IntRect(IntVec2(0, 0), IntVec2(last.x + 1, last.y + 1)), false);
        if (!heights) {
            return false;
        }

        out = Move(heights.Value().Grid());
        return true;
    }

    Result<IntRect> Mirror(const TerrainMirrorValues& values, Vec2d point) noexcept {
        return MirrorTerrain(GetWorld(), guid, base, values, point, sink);
    }

    MirrorReference Reference(const TerrainMirrorValues& values, int32 line,
                              bool clampsSource) const noexcept {
        MirrorReference reference;
        reference.operation = static_cast<int32>(values.operation);
        reference.line = line;
        reference.width = values.smoothingWidth;
        reference.last = last;
        reference.clampsSource = clampsSource;
        return reference;
    }

    // 예약을 지우고, 그 가운데 kind가 든 component 수를 답한다.
    usize TakeRequests(TerrainMergeKind kind) noexcept {
        Array<ObjectHandle> requested(TerrainAllocator());
        CHECK(PartsTakeRequests(GetWorld(), guid, kind, requested));
        return requested.Size();
    }

    // 예약을 꺼내 key의 component가 어떤 병합을 기다렸는지 답한다. count는 예약한 component 수다.
    TerrainMergeKind TakeKind(IntVec2 key, usize& count) noexcept {
        TerrainMergeBatch batch;
        CHECK(Subsystem().TakeMergeRequests(guid, batch));
        count = batch.components.Size();
        const ObjectHandle component = PartsComponent(GetWorld(), guid, key);
        for (const auto& request : batch.components) {
            if (request.component == component) {
                return request.kind;
            }
        }

        return TerrainMergeKind::None;
    }

    // 지형의 끝 정점이다.
    IntVec2 last;
    UndoSink sink;
};

} // namespace

// 여덟 방식을 정점마다 참조 계산과 견준다. 선이 가운데가 아니거나 폭이 지형보다 커도 같다.
TEST(Terrain_MirrorFormula) {
    const TerrainHeightGrid before = SculptRandomGrid(MirrorSeed, 0, MirrorWholeRange);
    const IntRect extent = before.bounds;
    for (int32 operation = 0; operation < MirrorOperationCount; ++operation) {
        const auto kind = static_cast<TerrainMirrorOperation>(operation);
        const bool splitsX = operation % 4 < 2;
        const int32 low = splitsX ? extent.min.x : extent.min.y;
        const int32 high = (splitsX ? extent.max.x : extent.max.y) - 1;
        for (const int32 line : {low + 1, (low + high) / 2, high - 5}) {
            for (const int32 width : {0, 1, 4, 1000}) {
                const double place = static_cast<double>(line) + 0.3;
                const auto mirror = TerrainMirror::Of(kind, width, Vec2d(place, place), extent);
                REQUIRE(mirror);
                CHECK(mirror->Line() == line);
                MirrorReference reference;
                reference.operation = operation;
                reference.line = line;
                reference.width = math::Min(width, math::Max(high - line, line - low));
                reference.first = extent.min;
                reference.last = IntVec2(extent.max.x - 1, extent.max.y - 1);
                CHECK(mirror->BlendWidth() == reference.width);
                const IntRect target = mirror->TargetRect();
                const IntRect readable = mirror->ReadRect();
                CHECK(extent.Contains(readable.min) && !target.IsEmpty());
                usize wrong = 0;
                for (int32 y = extent.min.y; y < extent.max.y; ++y) {
                    for (int32 x = extent.min.x; x < extent.max.x; ++x) {
                        const IntVec2 vertex(x, y);
                        const float amount = mirror->Amount(vertex);
                        wrong += target.Contains(vertex) != (amount > 0.0f) ? 1 : 0;
                        uint16 actual = before.At(x, y);
                        if (target.Contains(vertex)) {
                            const IntVec2 source = mirror->Source(vertex);
                            const IntVec2 held(
                                math::Clamp(source.x, extent.min.x, extent.max.x - 1),
                                math::Clamp(source.y, extent.min.y, extent.max.y - 1));
                            wrong += readable.Contains(held) && readable.Contains(vertex) ? 0 : 1;
                            actual =
                                TerrainMirror::Blend(actual, before.At(held.x, held.y), amount);
                        }

                        const double wanted = reference.At(
                            x, y, [&](int32 atX, int32 atY) { return before.At(atX, atY); });
                        wrong += IsMirrorNear(actual, wanted) ? 0 : 1;
                    }
                }

                CHECK(wrong == 0);
            }
        }
    }
}

// 선은 가장 가까운 정점 줄이고 지형 안쪽이어야 한다.
TEST(Terrain_MirrorLine) {
    const IntRect extent(IntVec2(-3, 10), IntVec2(6, 15));
    const auto lineOf = [&](TerrainMirrorOperation operation, Vec2d point) noexcept {
        const auto mirror = TerrainMirror::Of(operation, 0, point, extent);
        return mirror ? mirror->Line() : -100;
    };
    constexpr auto AlongX = TerrainMirrorOperation::MinusXToPlusX;
    constexpr auto AlongY = TerrainMirrorOperation::RotatePlusYToMinusY;
    CHECK(lineOf(AlongX, Vec2d(1.5, 0.0)) == 2 && lineOf(AlongX, Vec2d(-1.5, 0.0)) == -1);
    CHECK(lineOf(AlongX, Vec2d(-2.5, 0.0)) == -2 && lineOf(AlongX, Vec2d(4.49, 0.0)) == 4);
    CHECK(lineOf(AlongY, Vec2d(999.0, 11.2)) == 11);
    const double infinity = platform::PlatformMath::Infinity<double>();
    for (const double place : {-3.0, -2.6, 4.5, 5.0, 900.0, -1.0e300, infinity, -infinity,
                               static_cast<double>(platform::PlatformMath::QuietNaN<float>())}) {
        CHECK(lineOf(AlongX, Vec2d(place, 12.0)) == -100);
    }

    CHECK(!TerrainMirror::Of(AlongX, 0, Vec2d(0.0, 0.0), IntRect{}));
    const auto negative = TerrainMirror::Of(AlongX, -5, Vec2d(1.0, 0.0), extent);
    REQUIRE(negative);
    CHECK(negative->BlendWidth() == 0 && negative->Amount(IntVec2(1, 0)) == 0.5f);

    // 같은 값은 섞어도 그대로다.
    for (const uint16 value : {uint16{0}, uint16{1}, uint16{32769}, uint16{65535}}) {
        CHECK(TerrainMirror::Blend(value, value, 0.37f) == value);
    }

    TerrainMirrorValues values = MirrorSettings(AlongY, -4);
    CHECK(!values.IsValid());
    CHECK(values.Clamped().smoothingWidth == 0 && values.Clamped().operation == AlongY);
    values = MirrorSettings(static_cast<TerrainMirrorOperation>(MirrorOperationCount), 40000);
    CHECK(!values.IsValid() && values.Clamped().IsValid());
}

// 높이, 칠 layer, 구멍을 함께 옮긴다. 바뀐 component만 병합을 예약하고, 되돌리면 처음과 같다.
TEST(Terrain_MirrorMovesEverything) {
    MirrorScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(1, 9), IntVec2(9, 13), MirrorFull));
    REQUIRE(scene.Paint(OpsGrass, IntVec2(0, 0), IntVec2(14, 14), 100));
    REQUIRE(scene.Paint(EngineTerrainHoleLayerId, IntVec2(2, 11), IntVec2(3, 12), MirrorFull));
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    TerrainHeightGrid heights;
    REQUIRE(scene.ReadGrid(heights));
    const auto rock = [](int32 x, int32 y) noexcept {
        return x >= 1 && x <= 9 && y >= 9 && y <= 13 ? 255 : 0;
    };
    const auto hole = [](int32 x, int32 y) noexcept {
        return x >= 2 && x <= 3 && y >= 11 && y <= 12 ? 255 : 0;
    };
    const auto height = [&](int32 x, int32 y) noexcept { return heights.At(x, y); };
    for (const TerrainMirrorValues& values :
         {MirrorSettings(TerrainMirrorOperation::MinusXToPlusX, 0),
          MirrorSettings(TerrainMirrorOperation::RotatePlusYToMinusY, 3)}) {
        auto changed = scene.Mirror(values, Vec2d(7.2, 6.8));
        REQUIRE(changed);
        const MirrorReference reference = scene.Reference(values, 7, true);
        for (int32 y = 0; y <= scene.last.y; ++y) {
            for (int32 x = 0; x <= scene.last.x; ++x) {
                CHECK(
                    IsMirrorNear(scene.LayerHeight(scene.base, x, y), reference.At(x, y, height)));
                CHECK(IsMirrorNear(scene.LayerWeight(scene.base, OpsRock, x, y),
                                   reference.At(x, y, rock)));
                CHECK(IsMirrorNear(scene.LayerWeight(scene.base, EngineTerrainHoleLayerId, x, y),
                                   reference.At(x, y, hole)));
                CHECK(scene.LayerWeight(scene.base, OpsGrass, x, y) == 100);
            }
        }

        // 바위와 구멍이 오는 칸은 weight 병합도 예약한다.
        const bool goesRight = values.operation == TerrainMirrorOperation::MinusXToPlusX;
        usize count = 0;
        CHECK(!changed.Value().IsEmpty() && !scene.sink.records.IsEmpty());
        CHECK(scene.TakeKind(goesRight ? IntVec2(1, 1) : IntVec2(1, 0), count) ==
              (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
        CHECK(!goesRight || count == 2);
        scene.sink.Undo(world);
        Array<PartsValues> after(TerrainAllocator());
        REQUIRE(PartsRead(world, scene.guid, after));
        CHECK(PartsSame(before, after, true));
    }

    CHECK(scene.logs.ToolErrors() == 0 && scene.logs.ToolWarnings() == 0);
}

// 도착 쪽의 component만 예약한다. 이미 대칭이면 아무것도 바꾸지 않는다.
TEST(Terrain_MirrorSymmetricStays) {
    MirrorScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainMirrorValues sharp = MirrorSettings(TerrainMirrorOperation::PlusXToMinusX, 0);
    auto first = scene.Mirror(sharp, Vec2d(7.0, 7.0));
    REQUIRE(first);
    CHECK(first.Value().max.x <= 7 && !first.Value().IsEmpty());
    CHECK(scene.TakeRequests(TerrainMergeKind::Heightmap) == 2);
    const usize records = scene.sink.records.Size();
    for (const int32 width : {0, 5}) {
        for (const auto operation :
             {TerrainMirrorOperation::PlusXToMinusX, TerrainMirrorOperation::MinusXToPlusX}) {
            auto again = scene.Mirror(MirrorSettings(operation, width), Vec2d(7.0, 7.0));
            REQUIRE(again);
            CHECK(again.Value().IsEmpty() && scene.sink.records.Size() == records);
            CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));
        }
    }

    // 다른 edit layer의 모양은 보지 않는다.
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    auto empty = MirrorTerrain(scene.GetWorld(), scene.guid, upper,
                               MirrorSettings(TerrainMirrorOperation::MinusYToPlusY, 2),
                               Vec2d(7.0, 7.0), scene.sink);
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty() && scene.sink.records.Size() == records);
}

// 짧은 쪽을 긴 쪽으로 옮기면 지형 끝의 높이가 이어지고 weight는 그대로다.
TEST(Terrain_MirrorShortSide) {
    MirrorScene scene(2, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(1, 7), MirrorFull));
    REQUIRE(scene.Paint(OpsRock, IntVec2(12, 0), IntVec2(14, 7), 40));
    TerrainHeightGrid heights;
    REQUIRE(scene.ReadGrid(heights));
    REQUIRE(
        scene.Mirror(MirrorSettings(TerrainMirrorOperation::MinusXToPlusX, 0), Vec2d(4.0, 0.0)));
    for (int32 y = 0; y <= scene.last.y; ++y) {
        for (int32 x = 5; x <= scene.last.x; ++x) {
            CHECK(scene.LayerHeight(scene.base, x, y) == heights.At(math::Max(8 - x, 0), y));
        }

        CHECK(scene.LayerWeight(scene.base, OpsRock, 6, y) == 0);
        CHECK(scene.LayerWeight(scene.base, OpsRock, 7, y) == MirrorFull);
        CHECK(scene.LayerWeight(scene.base, OpsRock, 8, y) == MirrorFull);
        CHECK(scene.LayerWeight(scene.base, OpsRock, 9, y) == 0);
        CHECK(scene.LayerWeight(scene.base, OpsRock, 12, y) == 40);
    }
}

// 소스의 빈 칸은 이웃에서 이어 받은 높이를 주고 weight는 그대로 둔다. 도착의 빈 칸은 쓰지 않는다.
TEST(Terrain_MirrorMissingComponents) {
    MirrorScene scene(2, 2);
    REQUIRE(scene.ready && scene.RemoveComponent(IntVec2(0, 0)));
    REQUIRE(scene.Paint(OpsRock, IntVec2(7, 0), IntVec2(14, 14), 60));
    TerrainHeightGrid heights;
    REQUIRE(scene.ReadGrid(heights));
    REQUIRE(
        scene.Mirror(MirrorSettings(TerrainMirrorOperation::MinusXToPlusX, 0), Vec2d(7.0, 7.0)));
    for (int32 y = 0; y <= scene.last.y; ++y) {
        for (int32 x = 8; x <= scene.last.x; ++x) {
            CHECK(scene.LayerHeight(scene.base, x, y) == heights.At(14 - x, y));
            // y 7부터는 칠이 없는 칸 (0, 1)의 0이 온다.
            CHECK(scene.LayerWeight(scene.base, OpsRock, x, y) == (y < 7 ? 60 : 0));
        }
    }

    scene.sink.Undo(scene.GetWorld());
    REQUIRE(
        scene.Mirror(MirrorSettings(TerrainMirrorOperation::PlusXToMinusX, 0), Vec2d(7.0, 7.0)));
    CHECK(scene.LayerHeight(scene.base, 2, 9) == heights.At(12, 9));
    CHECK(PartsComponent(scene.GetWorld(), scene.guid, IntVec2(0, 0)).IsNull());
    CHECK(scene.logs.ToolErrors() == 0);
}

// 이웃도 없는 빈 칸에는 이어 받을 높이가 없다. 도착 쪽이 높이 0으로 꺼지지 않고 그대로다.
TEST(Terrain_MirrorFarGap) {
    MirrorScene scene(5, 1);
    REQUIRE(scene.ready);
    for (const int32 key : {1, 2, 3}) {
        REQUIRE(scene.RemoveComponent(IntVec2(key, 0)));
    }

    TerrainHeightGrid heights;
    REQUIRE(scene.ReadGrid(heights));
    // 도착의 칸 4(28–35)로 22–15가 온다. 21과 22는 칸 3의 것이고 나머지는 칸 2의 안쪽이다.
    REQUIRE(
        scene.Mirror(MirrorSettings(TerrainMirrorOperation::MinusXToPlusX, 0), Vec2d(25.0, 0.0)));
    for (int32 y = 0; y <= scene.last.y; ++y) {
        CHECK(scene.LayerHeight(scene.base, 28, y) == heights.At(22, y));
        CHECK(scene.LayerHeight(scene.base, 29, y) == heights.At(21, y));
        for (int32 x = 30; x <= scene.last.x; ++x) {
            CHECK(scene.LayerHeight(scene.base, x, y) == heights.At(x, y));
        }
    }
}

TEST(Terrain_MirrorRefuses) {
    MirrorScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const TerrainMirrorValues values = MirrorSettings(TerrainMirrorOperation::MinusXToPlusX, 1);
    const Vec2d center(3.0, 3.0);
    const auto failed = [&](const Guid& terrain, const Guid& layer, const TerrainMirrorValues& used,
                            Vec2d point, ErrorCode expected) noexcept {
        auto mirrored = MirrorTerrain(world, terrain, layer, used, point, scene.sink);
        return !mirrored && mirrored.Error() == expected && scene.sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid);
    };
    CHECK(failed(scene.guid, scene.base, MirrorSettings(values.operation, -1), center,
                 ErrorCode::InvalidArgument));
    CHECK(failed(scene.guid, scene.base, values, Vec2d(0.0, 3.0), ErrorCode::InvalidArgument));
    CHECK(failed(scene.guid, scene.base, values, Vec2d(7.0, 3.0), ErrorCode::InvalidArgument));
    CHECK(failed(Guid{3, 4}, scene.base, values, center, ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, values, center, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, scene.base, values, center, ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));
    REQUIRE(scene.Mirror(values, center));
    CHECK(!scene.sink.records.IsEmpty() && scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::mirror_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
