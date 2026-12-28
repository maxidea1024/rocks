// 영역 복사와 붙이기의 시험이다(Docs/Design/Terrain 8.9.7절 — 에디터 데이터 빌드): 정점 그대로의
// 복사, 돌린 상자, 선택 영역과 빈 칸의 비율, 제자리와 옮긴 자리의 붙이기, 뒤집기, 크기 바꾸기,
// 방식, 붓 세기, 칠 layer, 되돌리기, 클립보드 글자, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Region/TerrainRegionCopy.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPaste.h>
#include <TerrainTools/Region/TerrainRegionPlacement.h>
#include <TerrainTools/Region/TerrainRegionText.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::region_paste_tests_file {

namespace {

// 샘플의 높이를 16 bit 눈금으로 잰 허용 오차다(float로 담은 몫).
constexpr double PasteTexelTolerance = 0.02;
// 반올림한 값과 실수의 차이다.
constexpr double PasteRoundTolerance = 0.52;
constexpr uint8 PasteFull = 255;
const AssetId PasteUnknownLayer{Guid{0x7E57, 0x0C09}};

using ClipPointer = SharedPtr<const TerrainRegionClip>;

double PasteTexel(double localHeight) noexcept {
    return localHeight * static_cast<double>(TerrainHeightCodec::InverseHeightScale) +
           static_cast<double>(TerrainHeightCodec::MidValue);
}

struct PasteScene : SculptScene {
    PasteScene(int32 countX, int32 countY) noexcept
        : SculptScene(countX, countY, true, true), last(countX * PartsQuads, countY * PartsQuads) {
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

    // 지형 전체를 같은 높이로 만든다. 기록하지 않는다.
    bool Level(uint16 height) noexcept {
        Array<uint16> heights(TerrainAllocator());
        if (!heights.TryResize(static_cast<usize>(last.x + 1) * static_cast<usize>(last.y + 1))) {
            return false;
        }

        for (uint16& value : heights) {
            value = height;
        }

        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
        return edit &&
               edit.Value().Data().WriteHeights(base, {IntVec2(0, 0), last}, heights.View()).IsOk();
    }

    // [min, max] 정점을 덮는 상자다.
    TerrainRegionBox Fit(IntVec2 min, IntVec2 max) noexcept {
        auto fitted = TerrainRegionPlacement::Fit(GetWorld(), guid, base,
                                                  IntRect(min, IntVec2(max.x + 1, max.y + 1)));
        CHECK(fitted);
        return fitted ? fitted.Value() : TerrainRegionBox{};
    }

    TerrainRegionFrame Frame(const TerrainRegionBox& box) noexcept {
        const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(Subsystem(), guid);
        CHECK(space);
        const auto made = TerrainRegionFrame::Of(box, *space);
        CHECK(made);
        return made ? made.Value() : TerrainRegionFrame{};
    }

    // 상자를 정점 수만큼 옮긴다(정점 간격 100cm, 돌지 않은 지형).
    static TerrainRegionBox Moved(TerrainRegionBox box, double x, double y) noexcept {
        box.location.x += x * Spacing;
        box.location.y += y * Spacing;
        return box;
    }

    ClipPointer Copy(const TerrainRegionBox& box, TerrainRegionCopyOptions options = {}) noexcept {
        auto copied = CopyTerrainRegion(GetWorld(), guid, base, box, options);
        CHECK(copied);
        return copied ? Move(copied.Value()) : ClipPointer();
    }

    // 상자 전체에 붙인다.
    Result<IntRect> Paste(const TerrainRegionClip& clip,
                          const TerrainRegionPasteOptions& options) noexcept {
        TerrainStrokeBrush brush;
        brush.kind = TerrainBrushKind::Region;
        return PasteTerrainRegion(GetWorld(), guid, base, clip, options, values, brush, {}, sink);
    }

    static TerrainRegionPasteOptions In(const TerrainRegionBox& box) noexcept {
        TerrainRegionPasteOptions options;
        options.box = box;
        return options;
    }

    static constexpr double Spacing = 100.0;

    // 지형의 끝 정점이다.
    IntVec2 last;
    TerrainSculptValues values;
    UndoSink sink;
};

// 격자의 한 자리를 네 정점에서 섞은 값이다. read(x, y)는 정점의 값이다.
template <class Read>
double PasteBilinear(const Vec2d& place, Read&& read) noexcept {
    const int32 x = static_cast<int32>(math::Floor(place.x));
    const int32 y = static_cast<int32>(math::Floor(place.y));
    const double partX = place.x - x;
    const double partY = place.y - y;
    return (read(x, y) * (1.0 - partX) + read(x + 1, y) * partX) * (1.0 - partY) +
           (read(x, y + 1) * (1.0 - partX) + read(x + 1, y + 1) * partX) * partY;
}

bool PasteSameClip(const TerrainRegionClip& left, const TerrainRegionClip& right) noexcept {
    const auto same = [](const auto& one, const auto& other) noexcept {
        if (one.Size() != other.Size()) {
            return false;
        }

        for (usize index = 0; index < one.Size(); ++index) {
            if (one[index] != other[index]) {
                return false;
            }
        }

        return true;
    };
    if (left.id != right.id || left.samples != right.samples || left.size != right.size ||
        !same(left.heights, right.heights) || !same(left.ratios, right.ratios) ||
        left.layers.Size() != right.layers.Size()) {
        return false;
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        if (left.layers[index].layerInfo != right.layers[index].layerInfo ||
            !same(left.layers[index].weights, right.layers[index].weights)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 정점에 맞춘 상자는 정점의 값을 그대로 담는다. 지형의 칠 layer 전부와 구멍이 들고, 칠이 없는
// layer는 빈 배열이다.
TEST(Terrain_RegionCopyExact) {
    PasteScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(8, 14), 90));
    REQUIRE(scene.Paint(EngineTerrainHoleLayerId, IntVec2(9, 6), IntVec2(9, 6), PasteFull));
    const TerrainRegionBox box = scene.Fit(IntVec2(5, 4), IntVec2(10, 7));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip && clip->IsValid());
    CHECK(clip->samples == IntVec2(6, 4) && clip->ratios.IsEmpty());
    CHECK(math::Abs(clip->size.x - 600.0) < 1.0e-9 && math::Abs(clip->size.y - 400.0) < 1.0e-9);
    CHECK(clip->size.z == box.size.z && clip->id != Guid{});
    REQUIRE(clip->layers.Size() == 3);
    CHECK(clip->layers[0].layerInfo == OpsGrass && clip->layers[0].weights.IsEmpty());
    REQUIRE(clip->layers[1].layerInfo == OpsRock && clip->layers[1].weights.Size() == 24);
    REQUIRE(clip->layers[2].layerInfo == EngineTerrainHoleLayerId);
    REQUIRE(clip->layers[2].weights.Size() == 24);
    const TerrainRegionFrame frame = scene.Frame(box);
    for (int32 y = 0; y < 4; ++y) {
        for (int32 x = 0; x < 6; ++x) {
            const usize sample = clip->IndexOf(x, y);
            const double texel =
                PasteTexel(frame.ToLocalHeight(static_cast<double>(clip->heights[sample])));
            CHECK(math::Abs(texel - scene.LayerHeight(scene.base, x + 5, y + 4)) <
                  PasteTexelTolerance);
            CHECK(clip->layers[1].weights[sample] == (x + 5 <= 8 ? 90 : 0));
            CHECK(clip->layers[2].weights[sample] == (x + 5 == 9 && y + 4 == 6 ? PasteFull : 0));
        }
    }

    // 뒤집은 상자도 뒤집지 않고 복사한다. 높이만 복사할 수 있다.
    TerrainRegionBox flipped = box;
    flipped.size.x = -flipped.size.x;
    TerrainRegionCopyOptions heightsOnly;
    heightsOnly.copiesAllLayers = false;
    const ClipPointer same = scene.Copy(flipped, heightsOnly);
    REQUIRE(same && same->layers.IsEmpty() && same->SampleCount() == clip->SampleCount());
    CHECK(same->id != clip->id);
    for (usize index = 0; index < clip->SampleCount(); ++index) {
        CHECK(same->heights[index] == clip->heights[index]);
    }

    // 상자 밖의 높이는 바닥과 천장에서 잘린다.
    TerrainRegionBox low = box;
    low.size.z = 1.0;
    const ClipPointer clamped = scene.Copy(low);
    REQUIRE(clamped);
    for (const float height : clamped->heights) {
        CHECK(height == 1.0f);
    }

    CHECK(scene.sink.records.IsEmpty() && !scene.Subsystem().HasMergeRequests(scene.guid));
}

// 돌리고 정점에서 벗어난 상자는 둘레 네 정점의 섞은 값이다.
TEST(Terrain_RegionCopyRotated) {
    PasteScene scene(3, 3);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(10, 0), IntVec2(21, 21), 200));
    TerrainRegionBox box = scene.Fit(IntVec2(7, 7), IntVec2(14, 12));
    box = PasteScene::Moved(box, 0.3, -0.2);
    box.yaw = 25.0;
    // 돌려서 새로 드는 정점의 높이도 상자 안이게 한다.
    box.location.z -= 3000.0;
    box.size.z += 9000.0;
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip && clip->ratios.IsEmpty() && clip->samples == IntVec2(8, 6));
    const TerrainRegionFrame frame = scene.Frame(box);
    for (int32 y = 0; y < 6; ++y) {
        for (int32 x = 0; x < 8; ++x) {
            const usize sample = clip->IndexOf(x, y);
            const Vec2d vertex = frame.SampleVertex(IntVec2(x, y), clip->samples);
            const double height = PasteBilinear(vertex, [&](int32 column, int32 row) noexcept {
                return static_cast<double>(scene.LayerHeight(scene.base, column, row));
            });
            const double rock = PasteBilinear(vertex, [&](int32 column, int32 row) noexcept {
                return static_cast<double>(scene.LayerWeight(scene.base, OpsRock, column, row));
            });
            CHECK(math::Abs(
                      PasteTexel(frame.ToLocalHeight(static_cast<double>(clip->heights[sample]))) -
                      height) < PasteTexelTolerance);
            CHECK(math::Abs(static_cast<double>(clip->layers[1].weights[sample]) - rock) <
                  PasteRoundTolerance);
        }
    }
}

// 선택 영역은 비율이 되고, 빈 칸과 지형 밖은 비율이 0이다.
TEST(Terrain_RegionCopyRatios) {
    PasteScene scene(2, 2);
    REQUIRE(scene.ready);
    TerrainSelection& selection = *scene.Subsystem().FindSelection(scene.guid);
    const float mask[] = {1.0f, 0.25f, 0.0f, 0.5f};
    REQUIRE(selection.WriteRegion(IntVec2(2, 3), IntVec2(5, 3), mask));
    const TerrainRegionBox box = scene.Fit(IntVec2(2, 3), IntVec2(5, 4));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip && clip->ratios.Size() == 8);
    for (int32 x = 0; x < 4; ++x) {
        CHECK(clip->ratios[clip->IndexOf(x, 0)] == mask[x]);
        CHECK(clip->ratios[clip->IndexOf(x, 1)] == 0.0f);
    }

    // 덮는 영역이 없는 상자는 복사할 것이 없다. 영역을 보지 않으면 모두 복사한다.
    TerrainRegionCopyOptions whole;
    whole.usesRegion = false;
    const TerrainRegionBox away = scene.Fit(IntVec2(9, 9), IntVec2(12, 12));
    CHECK(!scene.Copy(away));
    const ClipPointer full = scene.Copy(away, whole);
    CHECK(full && full->ratios.IsEmpty());

    REQUIRE(scene.RemoveComponent(IntVec2(1, 0)));
    const ClipPointer gap = scene.Copy(scene.Fit(IntVec2(5, 4), IntVec2(10, 8)), whole);
    REQUIRE(gap && !gap->ratios.IsEmpty());
    for (int32 y = 0; y < 5; ++y) {
        for (int32 x = 0; x < 6; ++x) {
            // 칸 (1, 0)의 안쪽만 비었다. 경계의 정점은 이웃 칸도 갖는다.
            const bool isMissing = x + 5 > 7 && y + 4 < 7;
            CHECK(gap->ratios[gap->IndexOf(x, y)] == (isMissing ? 0.0f : 1.0f));
        }
    }

    const ClipPointer edge =
        scene.Copy(PasteScene::Moved(scene.Fit(IntVec2(0, 8), IntVec2(3, 10)), -2.0, 0.0), whole);
    REQUIRE(edge && !edge->ratios.IsEmpty());
    CHECK(edge->ratios[1] == 0.0f && edge->ratios[2] == 1.0f);
    CHECK(!scene.Copy(PasteScene::Moved(away, 500.0, 0.0), whole));
}

// 제자리에 붙이면 그대로고, 땅을 고친 뒤 붙이면 복사한 때로 돌아온다.
TEST(Terrain_RegionPasteSamePlace) {
    PasteScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(9, 14), 90));
    REQUIRE(scene.Paint(OpsGrass, IntVec2(4, 4), IntVec2(6, 6), 31));
    const TerrainRegionBox box = scene.Fit(IntVec2(2, 3), IntVec2(11, 9));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip);
    auto pasted = scene.Paste(*clip, PasteScene::In(box));
    REQUIRE(pasted);
    CHECK(pasted.Value().IsEmpty() && scene.sink.records.IsEmpty());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));

    World& world = scene.GetWorld();
    REQUIRE(scene.Level(20000));
    REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(14, 14), 5));
    REQUIRE(scene.Paint(OpsGrass, IntVec2(0, 0), IntVec2(14, 14), 200));
    REQUIRE(scene.Paint(EngineTerrainHoleLayerId, IntVec2(0, 0), IntVec2(14, 14), PasteFull));
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    pasted = scene.Paste(*clip, PasteScene::In(box));
    REQUIRE(pasted);
    CHECK(pasted.Value() == IntRect(IntVec2(2, 3), IntVec2(12, 10)));
    for (int32 y = 0; y <= scene.last.y; ++y) {
        for (int32 x = 0; x <= scene.last.x; ++x) {
            const bool isInside = x >= 2 && x <= 11 && y >= 3 && y <= 9;
            const bool isGrass = x >= 4 && x <= 6 && y >= 4 && y <= 6;
            CHECK(scene.LayerHeight(scene.base, x, y) ==
                  (isInside ? PartsHeight(static_cast<usize>(x), static_cast<usize>(y)) : 20000));
            CHECK(scene.LayerWeight(scene.base, OpsRock, x, y) ==
                  (isInside ? (x <= 9 ? 90 : 0) : 5));
            CHECK(scene.LayerWeight(scene.base, OpsGrass, x, y) ==
                  (isInside ? (isGrass ? 31 : 0) : 200));
            CHECK(scene.LayerWeight(scene.base, EngineTerrainHoleLayerId, x, y) ==
                  (isInside ? 0 : PasteFull));
        }
    }

    CHECK(scene.Subsystem().HasMergeRequests(scene.guid));
    scene.sink.Undo(world);
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(PartsSame(before, after, true));
    CHECK(scene.logs.ToolErrors() == 0 && scene.logs.ToolWarnings() == 0);
}

// 옮기고, 뒤집고, 90도 돌린 자리에 정점의 값이 그대로 온다.
TEST(Terrain_RegionPasteMoved) {
    PasteScene scene(3, 3);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(3, 3), 150));
    const TerrainRegionBox box = scene.Fit(IntVec2(1, 2), IntVec2(6, 5));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip);
    const auto source = [](int32 x, int32 y) noexcept {
        return PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
    };

    REQUIRE(scene.Paste(*clip, PasteScene::In(PasteScene::Moved(box, 10.0, 7.0))));
    TerrainRegionBox flipped = PasteScene::Moved(box, 10.0, 13.0);
    flipped.size.x = -flipped.size.x;
    REQUIRE(scene.Paste(*clip, PasteScene::In(flipped)));
    for (int32 y = 2; y <= 5; ++y) {
        for (int32 x = 1; x <= 6; ++x) {
            CHECK(scene.LayerHeight(scene.base, x + 10, y + 7) == source(x, y));
            CHECK(scene.LayerHeight(scene.base, 17 - x, y + 13) == source(x, y));
            CHECK(scene.LayerWeight(scene.base, OpsRock, 17 - x, y + 13) ==
                  (x <= 3 && y <= 3 ? 150 : 0));
        }
    }

    // 상자의 X가 지형의 +Y가 되므로 (x, y)의 값이 (가운데 − y, 가운데 + x)로 간다. 처음의 가운데는
    // (3.5, 3.5)이고 옮긴 가운데는 (3.5, 17.5)다.
    TerrainRegionBox turned = PasteScene::Moved(box, 0.0, 14.0);
    turned.yaw = 90.0;
    REQUIRE(scene.Paste(*clip, PasteScene::In(turned)));
    for (int32 y = 2; y <= 5; ++y) {
        for (int32 x = 1; x <= 6; ++x) {
            CHECK(scene.LayerHeight(scene.base, 7 - y, 14 + x) == source(x, y));
        }
    }
}

// 두 배로 늘인 상자도 가운데에 대해 대칭이고, 끝의 정점은 지금 값과 섞인다.
TEST(Terrain_RegionPasteScaled) {
    PasteScene scene(3, 2);
    REQUIRE(scene.ready);
    const TerrainRegionBox box = scene.Fit(IntVec2(1, 1), IntVec2(4, 4));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip);
    constexpr uint16 Ground = 31000;
    REQUIRE(scene.Level(Ground));
    TerrainRegionBox wide = PasteScene::Moved(box, 7.0, 4.0);
    wide.size.x *= 2.0;
    wide.size.y *= 2.0;
    auto pasted = scene.Paste(*clip, PasteScene::In(wide));
    REQUIRE(pasted);
    // 가운데 (9.5, 6.5)에서 8정점이다.
    CHECK(pasted.Value() == IntRect(IntVec2(6, 3), IntVec2(14, 11)));
    const TerrainRegionFrame frame = scene.Frame(wide);
    for (int32 y = 3; y <= 10; ++y) {
        for (int32 x = 6; x <= 13; ++x) {
            const Vec2d place = frame.SampleAt(
                Vec2d(static_cast<double>(x), static_cast<double>(y)), clip->samples);
            CHECK(math::Abs(place.x - ((x - 6) * 0.5 - 0.25)) < 1.0e-9);
            const double wanted = PasteBilinear(place, [&](int32 column, int32 row) noexcept {
                const bool hasSample = column >= 0 && column < 4 && row >= 0 && row < 4;
                return static_cast<double>(hasSample ? PartsHeight(static_cast<usize>(column) + 1,
                                                                   static_cast<usize>(row) + 1)
                                                     : Ground);
            });
            CHECK(math::Abs(scene.LayerHeight(scene.base, x, y) - wanted) < PasteRoundTolerance);
        }
    }

    // 높이를 두 배로 늘인 상자는 바닥에서 두 배 높다. 맞춘 높이는 상자를 꽉 채운다.
    TerrainRegionPasteOptions tall = PasteScene::In(box);
    tall.box.size.z *= 2.0;
    REQUIRE(scene.Paste(*clip, tall));
    const TerrainRegionFrame old = scene.Frame(box);
    const double local = static_cast<double>(TerrainHeightCodec::ToLocalHeight(PartsHeight(2, 3)));
    CHECK(math::Abs(scene.LayerHeight(scene.base, 2, 3) -
                    PasteTexel(old.baseHeight + (local - old.baseHeight) * 2.0)) <
          PasteRoundTolerance);
    const Optional<TerrainRegionHeightFit> fit = clip->FitHeights();
    REQUIRE(fit);
    TerrainRegionPasteOptions fitted = PasteScene::In(box);
    fitted.heights = *fit;
    REQUIRE(scene.Paste(*clip, fitted));
    uint16 low = 0xFFFF;
    uint16 high = 0;
    for (int32 y = 1; y <= 4; ++y) {
        for (int32 x = 1; x <= 4; ++x) {
            low = math::Min(low, scene.LayerHeight(scene.base, x, y));
            high = math::Max(high, scene.LayerHeight(scene.base, x, y));
        }
    }

    CHECK(math::Abs(low - PasteTexel(old.ToLocalHeight(0.0))) < PasteRoundTolerance);
    CHECK(math::Abs(high - PasteTexel(old.ToLocalHeight(1.0))) < PasteRoundTolerance);
}

// Raise와 Lower가 막은 정점은 weight도 그대로다.
TEST(Terrain_RegionPasteModes) {
    for (const TerrainPasteMode mode :
         {TerrainPasteMode::Both, TerrainPasteMode::Raise, TerrainPasteMode::Lower}) {
        PasteScene scene(2, 1);
        REQUIRE(scene.ready);
        REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(14, 7), PasteFull));
        const TerrainRegionBox box = scene.Fit(IntVec2(0, 0), IntVec2(14, 7));
        const ClipPointer clip = scene.Copy(box);
        REQUIRE(clip);
        constexpr uint16 Ground = 30600;
        REQUIRE(scene.Level(Ground));
        REQUIRE(scene.Paint(OpsRock, IntVec2(0, 0), IntVec2(14, 7), 10));
        TerrainRegionPasteOptions options = PasteScene::In(box);
        options.mode = mode;
        REQUIRE(scene.Paste(*clip, options));
        usize pasted = 0;
        for (int32 y = 0; y <= 7; ++y) {
            for (int32 x = 0; x <= 14; ++x) {
                const uint16 source = PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
                const bool isPasted =
                    mode == TerrainPasteMode::Both ||
                    (mode == TerrainPasteMode::Raise ? source > Ground : source < Ground);
                pasted += isPasted ? 1 : 0;
                CHECK(scene.LayerHeight(scene.base, x, y) == (isPasted ? source : Ground));
                CHECK(scene.LayerWeight(scene.base, OpsRock, x, y) == (isPasted ? PasteFull : 10));
            }
        }

        CHECK(pasted > 0 && (mode == TerrainPasteMode::Both || pasted < 120));
    }
}

// 원 붓은 붓 값 × 세기만큼 옮기고 1을 넘지 않는다. 선택 영역의 mask와 복사본의 비율도 곱한다.
TEST(Terrain_RegionPasteAmounts) {
    PasteScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainRegionBox box = scene.Fit(IntVec2(0, 0), scene.last);
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip);
    constexpr uint16 Ground = 33000;
    scene.values.brushRadius = 400.0f;
    scene.values.brushFalloff = 0.5f;
    TerrainStrokeBrush brush;
    const TerrainBrushPosition positions[] = {{Vec2d(7.0, 7.0)}};
    TerrainCircleBrush circle;
    circle.radius = 4.0f;
    circle.falloff = 0.5f;
    circle.shape = scene.values.brushShape;
    TerrainBrushValues amounts;
    REQUIRE(circle.Evaluate(positions, IntRect(IntVec2(0, 0), IntVec2(15, 15)), amounts));
    for (const float strength : {0.4f, 3.0f}) {
        REQUIRE(scene.Level(Ground));
        scene.values.strength = strength;
        auto pasted =
            PasteTerrainRegion(scene.GetWorld(), scene.guid, scene.base, *clip, PasteScene::In(box),
                               scene.values, brush, positions, scene.sink);
        REQUIRE(pasted && !pasted.Value().IsEmpty());
        for (int32 y = 0; y <= 14; ++y) {
            for (int32 x = 0; x <= 14; ++x) {
                const double value = amounts.bounds.Contains(IntVec2(x, y))
                                         ? static_cast<double>(amounts.At(x, y))
                                         : 0.0;
                const double amount = math::Min(value * static_cast<double>(strength), 1.0);
                const double source = PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
                CHECK(math::Abs(scene.LayerHeight(scene.base, x, y) -
                                (Ground + (source - Ground) * amount)) < PasteRoundTolerance);
            }
        }
    }

    // Region 붓은 세기를 보지 않는다. mask와 복사본의 비율은 곱한다.
    REQUIRE(scene.Level(Ground));
    TerrainRegionClip half;
    half.id = Guid{1, 2};
    half.samples = clip->samples;
    half.size = clip->size;
    REQUIRE(half.heights.TryAppend(clip->heights.View()));
    REQUIRE(half.ratios.TryResize(half.heights.Size()));
    for (float& ratio : half.ratios) {
        ratio = 0.5f;
    }

    const float mask[] = {1.0f, 0.5f};
    REQUIRE(scene.Subsystem()
                .FindSelection(scene.guid)
                ->WriteRegion(IntVec2(3, 3), IntVec2(4, 3), mask));
    scene.values.strength = 0.1f;
    scene.values.invertsRegion = false;
    auto masked = scene.Paste(half, PasteScene::In(box));
    REQUIRE(masked);
    CHECK(masked.Value() == IntRect(IntVec2(3, 3), IntVec2(5, 4)));
    CHECK(math::Abs(scene.LayerHeight(scene.base, 3, 3) -
                    (Ground + (PartsHeight(3, 3) - Ground) * 0.5)) < 1.02);
    CHECK(math::Abs(scene.LayerHeight(scene.base, 4, 3) -
                    (Ground + (PartsHeight(4, 3) - Ground) * 0.25)) < 1.02);
}

// 이 지형의 목록에 없는 layer는 건너뛰고 수를 센다. 구멍은 목록에 없어도 붙는다.
TEST(Terrain_RegionPasteUnknownLayers) {
    PasteScene scene(1, 1);
    REQUIRE(scene.ready);
    TerrainRegionClip clip;
    clip.id = Guid{5, 6};
    clip.samples = IntVec2(2, 1);
    clip.size = Vec3d(200.0, 100.0, 100.0);
    REQUIRE(clip.heights.TryResize(2));
    for (const AssetId& layerInfo : {PasteUnknownLayer, EngineTerrainHoleLayerId, OpsRock}) {
        TerrainRegionClipLayer layer;
        layer.layerInfo = layerInfo;
        REQUIRE(layer.weights.TryResize(2));
        layer.weights[0] = PasteFull;
        REQUIRE(clip.layers.TryPushBack(Move(layer)));
    }

    TerrainRegionClipLayer empty;
    empty.layerInfo = AssetId{Guid{9, 9}};
    REQUIRE(clip.layers.TryPushBack(Move(empty)));
    REQUIRE(clip.IsValid());
    CHECK(CountMissingTerrainRegionLayers(*PartsInfo(scene.GetWorld(), scene.guid), clip) == 1);
    REQUIRE(scene.Paste(clip, PasteScene::In(scene.Fit(IntVec2(3, 3), IntVec2(4, 3)))));
    CHECK(scene.LayerWeight(scene.base, EngineTerrainHoleLayerId, 3, 3) == PasteFull);
    CHECK(scene.LayerWeight(scene.base, OpsRock, 3, 3) == PasteFull);
    CHECK(scene.LayerWeight(scene.base, OpsRock, 4, 3) == 0);
    CHECK(scene.LayerWeight(scene.base, PasteUnknownLayer, 3, 3) == 0);
}

TEST(Terrain_RegionCopyPasteRefuse) {
    PasteScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const TerrainRegionBox box = scene.Fit(IntVec2(1, 1), IntVec2(4, 4));
    const ClipPointer clip = scene.Copy(box);
    REQUIRE(clip);
    const auto copyFails = [&](const Guid& terrain, const Guid& layer, const TerrainRegionBox& used,
                               ErrorCode wanted) noexcept {
        const auto copied = CopyTerrainRegion(world, terrain, layer, used, {});
        return !copied && copied.Error() == wanted;
    };
    TerrainRegionBox bad = box;
    bad.size.z = -1.0;
    CHECK(copyFails(scene.guid, scene.base, bad, ErrorCode::InvalidArgument));
    TerrainRegionBox huge = box;
    huge.size.x = 100.0 * (TerrainRegionClip::MaxSide + 1);
    CHECK(copyFails(scene.guid, scene.base, huge, ErrorCode::CapacityExceeded));
    huge.size.x = 100.0 * 9000.0;
    huge.size.y = 100.0 * 9000.0;
    CHECK(copyFails(scene.guid, scene.base, huge, ErrorCode::CapacityExceeded));
    huge.size.x = 1.0e300;
    CHECK(copyFails(scene.guid, scene.base, huge, ErrorCode::CapacityExceeded));
    CHECK(copyFails(Guid{3, 4}, scene.base, box, ErrorCode::NotFound));
    CHECK(copyFails(scene.guid, Guid{3, 4}, box, ErrorCode::InvalidArgument));

    TerrainStrokeBrush region;
    region.kind = TerrainBrushKind::Region;
    const auto pasteFails = [&](const Guid& layer, const TerrainRegionClip& used,
                                const TerrainRegionPasteOptions& options,
                                ErrorCode wanted) noexcept {
        const auto pasted = PasteTerrainRegion(world, scene.guid, layer, used, options,
                                               scene.values, region, {}, scene.sink);
        return !pasted && pasted.Error() == wanted && scene.sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid);
    };
    const TerrainRegionPasteOptions moved = PasteScene::In(PasteScene::Moved(box, 1.0, 0.0));
    CHECK(pasteFails(scene.base, TerrainRegionClip{}, moved, ErrorCode::InvalidArgument));
    CHECK(pasteFails(scene.base, *clip, PasteScene::In(bad), ErrorCode::InvalidArgument));
    CHECK(pasteFails(Guid{3, 4}, *clip, moved, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(pasteFails(scene.base, *clip, moved, ErrorCode::PermissionDenied));
    // 잠긴 layer도 복사할 수 있다.
    CHECK(scene.Copy(box));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));
    REQUIRE(scene.Paste(*clip, moved));
    CHECK(!scene.sink.records.IsEmpty() && scene.logs.ToolErrors() == 0);

    // 지형 밖에 붙이면 아무것도 하지 않는다.
    const usize records = scene.sink.records.Size();
    auto outside = scene.Paste(*clip, PasteScene::In(PasteScene::Moved(box, 90.0, 0.0)));
    CHECK(outside && outside.Value().IsEmpty() && scene.sink.records.Size() == records);
}

TEST(Terrain_RegionTextRoundTrip) {
    PasteScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Paint(OpsRock, IntVec2(2, 2), IntVec2(9, 9), 77));
    const TerrainRegionBox box = scene.Fit(IntVec2(1, 1), IntVec2(12, 9));
    const ClipPointer whole = scene.Copy(box);
    const float mask[] = {0.5f};
    REQUIRE(scene.Subsystem()
                .FindSelection(scene.guid)
                ->WriteRegion(IntVec2(5, 5), IntVec2(5, 5), mask));
    const ClipPointer partial = scene.Copy(box);
    REQUIRE(whole && partial && whole->ratios.IsEmpty() && !partial->ratios.IsEmpty());
    for (const ClipPointer& clip : {whole, partial}) {
        auto text = TerrainRegionText::Write(*clip);
        REQUIRE(text);
        const Optional<Guid> id = TerrainRegionText::FindId(text.Value().View());
        CHECK(id && *id == clip->id);
        auto read = TerrainRegionText::Read(text.Value().View());
        REQUIRE(read && read.Value());
        CHECK(PasteSameClip(*read.Value(), *clip));
    }

    CHECK(!TerrainRegionText::Write(TerrainRegionClip{}));
}

// 잘리거나 바뀐 글자는 모두 CorruptData고, 다른 앱의 글자는 복사본이 아니다.
TEST(Terrain_RegionTextDamage) {
    PasteScene scene(1, 1);
    REQUIRE(scene.ready);
    const ClipPointer clip = scene.Copy(scene.Fit(IntVec2(1, 1), IntVec2(3, 2)));
    REQUIRE(clip);
    auto written = TerrainRegionText::Write(*clip);
    REQUIRE(written);
    const StringView text = written.Value().View();
    const auto isCorrupt = [](StringView damaged) noexcept {
        const auto read = TerrainRegionText::Read(damaged);
        return !read && read.Error() == ErrorCode::CorruptData;
    };
    for (usize length = 0; length < text.ByteCount(); ++length) {
        CHECK(isCorrupt(StringView(text.Data(), length)));
    }

    Array<char> changed(TerrainAllocator());
    REQUIRE(changed.TryAppend(Span<const char>(text.Data(), text.ByteCount())));
    for (usize place = 0; place < changed.Size(); ++place) {
        const char before = changed[place];
        changed[place] = before == 'A' ? 'B' : 'A';
        const StringView damaged(changed.Data(), changed.Size());
        // id의 16진 대소문자처럼 뜻이 같은 글자는 그대로 읽힌다.
        const auto read = TerrainRegionText::Read(damaged);
        const bool isSameId = !read || (before == 'a' && PasteSameClip(*read.Value(), *clip));
        CHECK(isSameId && (read || read.Error() == ErrorCode::CorruptData));
        changed[place] = before;
    }

    for (const StringView other :
         {StringView(""), StringView("RocksTerrainRegion "),
          StringView("RocksTerrainRegion 1 not-an-id"), StringView("Begin Map\nBegin Level"),
          StringView(" RocksTerrainRegion 1 ")}) {
        CHECK(!TerrainRegionText::FindId(other) && isCorrupt(other));
    }

    // Windows 클립보드를 거치면 줄바꿈이 CRLF다.
    String windows(TerrainAllocator());
    REQUIRE(windows.TryAssign(text) && windows.TryReplace("\n", "\r\n"));
    const auto carried = TerrainRegionText::Read(windows.View());
    REQUIRE(carried);
    CHECK(PasteSameClip(*carried.Value(), *clip));

    // 모르는 판도 복사본인 것은 알지만 읽지 않는다.
    String newer(TerrainAllocator());
    REQUIRE(newer.TryAssign(text));
    REQUIRE(newer.TryReplace("RocksTerrainRegion 1 ", "RocksTerrainRegion 12 "));
    CHECK(TerrainRegionText::FindId(newer.View()) && isCorrupt(newer.View()));
}

TEST(Terrain_RegionClipValidity) {
    TerrainRegionClip clip;
    CHECK(!clip.IsValid() && !clip.FitHeights());
    clip.id = Guid{1, 1};
    clip.samples = IntVec2(2, 2);
    clip.size = Vec3d(1.0, 1.0, 1.0);
    REQUIRE(clip.heights.TryResize(4) && clip.ratios.TryResize(4));
    // 높이가 모두 같으면 맞출 것이 없다.
    CHECK(clip.IsValid() && !clip.FitHeights());
    clip.heights[0] = 0.25f;
    clip.heights[1] = 0.75f;
    clip.heights[2] = 1.0f;
    clip.ratios[0] = 1.0f;
    clip.ratios[1] = 0.5f;
    // 비율이 0인 샘플은 보지 않는다.
    const Optional<TerrainRegionHeightFit> fit = clip.FitHeights();
    REQUIRE(fit);
    CHECK(fit->base == 0.25 && fit->scale == 2.0);
    clip.heights[3] = 1.5f;
    CHECK(!clip.IsValid());
    clip.heights[3] = 0.0f;
    clip.size.z = 0.0;
    CHECK(!clip.IsValid());
    clip.size.z = 1.0;
    clip.samples.x = 3;
    CHECK(!clip.IsValid());
    clip.samples.x = 2;
    for (usize index = 0; index < 2; ++index) {
        TerrainRegionClipLayer layer;
        layer.layerInfo = OpsRock;
        REQUIRE(clip.layers.TryPushBack(Move(layer)));
        // 같은 layer가 두 번 들 수 없다.
        CHECK(clip.IsValid() == (index == 0));
    }

    // layer 수의 상한이다.
    clip.layers.Clear();
    for (usize index = 0; index < TerrainRegionClip::MaxLayers; ++index) {
        TerrainRegionClipLayer layer;
        layer.layerInfo = AssetId{Guid{2, index + 1}};
        REQUIRE(clip.layers.TryPushBack(Move(layer)));
    }

    CHECK(clip.IsValid() && TerrainRegionText::Write(clip));
    TerrainRegionClipLayer last;
    last.layerInfo = AssetId{Guid{3, 1}};
    REQUIRE(clip.layers.TryPushBack(Move(last)));
    CHECK(!clip.IsValid());
}

} // namespace rocks::test::terrain_sculpt_world::region_paste_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
