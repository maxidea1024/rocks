// 편집 데이터 접점 시험(Docs/Design/Terrain 5.5절 TN1e 세부, 12.1절 "편집 데이터"·"합성 읽기"·"겹침
// 정점", 10.1절 TN1e).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_edit_data_tests_file {

namespace {

constexpr int32 Size = 7; // component 크기(quad) — 정점 8 × 8
constexpr int32 Side = Size + 1;
constexpr usize VertexCount = static_cast<usize>(Side) * Side;
constexpr uint16 Flat = 32768;
constexpr Guid BaseLayer{1, 1};
constexpr Guid TopLayer{2, 2};
constexpr Guid SplineLayer{3, 3};
constexpr AssetId Grass{Guid{10, 1}};
constexpr AssetId Rock{Guid{10, 2}};
constexpr Guid AllLayers[] = {BaseLayer, TopLayer, SplineLayer};
constexpr int32 MaxComponents = 16;
constexpr char ReconcileLayerTemplate[] =
    "Terrain '{Terrain}' component at ({X}, {Y}): {Plane} plane of edit layer {Layer} differs "
    "from component at ({SourceX}, {SourceY}) on shared vertex ({VertexX}, {VertexY}); {Count} "
    "value(s) set to the smaller section base";
constexpr char ReconcileMergedTemplate[] =
    "Terrain '{Terrain}' component at ({X}, {Y}): {Plane} plane differs from component at "
    "({SourceX}, {SourceY}) on shared vertex ({VertexX}, {VertexY}); {Count} value(s) set to "
    "the smaller section base";

usize VertexIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * Side + static_cast<usize>(x);
}

// 기록을 모으고(쓰기 전 값 사본 포함) 정한 차례에 실패할 수 있는 sink다.
class RecordingSink final : public TerrainChangeSink {
public:
    static constexpr int32 MaxRecords = 16;
    static constexpr usize MaxValues = 256;

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        if (count == failAt) {
            ++count;
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        if (count < MaxRecords) {
            Saved& saved = records[count];
            saved.record = change;
            saved.valueCount = math::Min(change.before16.Size() + change.before8.Size(), MaxValues);
            for (usize index = 0; index < saved.valueCount; ++index) {
                saved.values[index] =
                    change.before16.Size() != 0 ? change.before16[index] : change.before8[index];
            }
        }

        ++count;
        return Result<void>::Success();
    }

    // TerrainEditData는 layer 항목을 바꾸지 않는다(부르면 시험 실패).
    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        ++layerEntries;
        return Result<void>::Success();
    }

    struct Saved {
        TerrainChangeRecord record;
        usize valueCount = 0;
        uint32 values[MaxValues] = {};
    };

    Saved records[MaxRecords];
    int32 count = 0;
    int32 layerEntries = 0;
    int32 failAt = -1;
};

// component 편집 원천 묶음(표준 layer 둘·spline layer 하나)을 칸 좌표로 만든다.
struct EditFixture {
    explicit EditFixture(Span<const IntVec2> cells) noexcept {
        ready = Build(cells);
    }

    bool Build(Span<const IntVec2> cells) noexcept {
        if (cells.Size() > MaxComponents) {
            return false;
        }

        for (usize index = 0; index < cells.Size(); ++index) {
            auto created = TerrainComponentEditData::TryCreate(Size);
            if (!created) {
                return false;
            }

            data[index] = Move(created.Value());
            for (const Guid& guid : AllLayers) {
                if (!data[index].TryAddLayer(guid)) {
                    return false;
                }
            }

            components[index].sectionBase = IntVec2(cells[index].x * Size, cells[index].y * Size);
            components[index].data = &data[index];
        }

        componentCount = cells.Size();
        layers[0].layerGuid = BaseLayer;
        layers[1].layerGuid = TopLayer;
        layers[1].heightAlpha = 0.5f;
        layers[2].layerGuid = SplineLayer;
        layers[2].heightBlendMode = TerrainHeightBlendMode::LegacyAlphaBlend;
        return true;
    }

    Result<TerrainEditData> Create(TerrainChangeSink& sink) noexcept {
        return TerrainEditData::Create(Size,
                                       Span<const TerrainEditComponent>(components, componentCount),
                                       Span<const TerrainEditLayerState>(layers), sink);
    }

    TerrainEditLayerData& Layer(usize component, const Guid& guid) noexcept {
        return *data[component].FindLayer(guid);
    }

    TerrainComponentEditData data[MaxComponents];
    TerrainEditComponent components[MaxComponents];
    TerrainEditLayerState layers[3];
    usize componentCount = 0;
    bool ready = false;
};

// 시험 동안 Manual LogSystem에 붙여 Error 로그를 템플릿으로 센다.
class EditLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 320;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = math::Min(event.messageTemplate.ByteCount(), TextBytes - 1);
            for (usize index = 0; index < bytes; ++index) {
                templates[count][index] = event.messageTemplate.Data()[index];
            }

            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct EditLogs {
    EditLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        ready = logs.Start() && logs.AddSink(capture);
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        uint32 matches = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            if (capture.levels[index] == level && StringView(capture.templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    SystemAllocator allocator;
    EditLogCapture capture;
    LogSystem logs;
    bool ready = false;
};

// 정점이 어느 component 정점 범위에 드는가(건너뛴 정점 수의 무차별 참조).
usize BruteForceSkipped(Span<const IntVec2> cells, const TerrainVertexRect& rect) noexcept {
    usize skipped = 0;
    for (int32 y = rect.min.y; y <= rect.max.y; ++y) {
        for (int32 x = rect.min.x; x <= rect.max.x; ++x) {
            bool covered = false;
            for (const IntVec2& cell : cells) {
                if (x >= cell.x * Size && x <= cell.x * Size + Size && y >= cell.y * Size &&
                    y <= cell.y * Size + Size) {
                    covered = true;
                    break;
                }
            }

            skipped += covered ? 0 : 1;
        }
    }

    return skipped;
}

struct EditTestRandom {
    uint32 state = 0x2545F491u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

} // namespace

// 2 × 2 component 묶음에 경계·모서리를 걸친 높이 쓰기: 걸친 component 모두에 같은 값, sink 기록,
// 되읽기, ComponentsInRect 순서.
TEST(TerrainTools_EditDataWriteHeightsAcrossComponents) {
    const IntVec2 cells[] = {IntVec2(1, 1), IntVec2(0, 0), IntVec2(1, 0), IntVec2(0, 1)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    RecordingSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    const TerrainVertexRect rect{IntVec2(5, 6), IntVec2(9, 8)}; // 5 × 3, 경계 x = 7·y = 7
    uint16 values[15];
    for (uint16 index = 0; index < 15; ++index) {
        values[index] = static_cast<uint16>(1000 + index);
    }

    auto written = edit.Value().WriteHeights(BaseLayer, rect, values);
    REQUIRE(written);
    CHECK(written.Value().skippedVertices == 0);
    // 기록: 행 우선 sectionBase 순서 (0,0)·(7,0)·(0,7)·(7,7) = 입력 1·2·3·0.
    REQUIRE(sink.count == 4);
    CHECK(sink.records[0].record.componentIndex == 1);
    CHECK(sink.records[1].record.componentIndex == 2);
    CHECK(sink.records[2].record.componentIndex == 3);
    CHECK(sink.records[3].record.componentIndex == 0);
    const TerrainChangeRecord& first = sink.records[0].record;
    CHECK(first.plane == TerrainChangePlane::Heights && first.layerGuid == BaseLayer);
    CHECK(first.localRect.min == IntVec2(5, 6) && first.localRect.max == IntVec2(7, 7));
    CHECK(sink.records[0].valueCount == 6 && sink.records[0].values[0] == Flat);
    CHECK(first.planeExisted);
    const TerrainChangeRecord& last = sink.records[3].record;
    CHECK(last.localRect.min == IntVec2(0, 0) && last.localRect.max == IntVec2(2, 1));

    // 겹친 정점 (7, 7)은 네 component 모두 같은 값이다(값 배열 (2, 1) = 1000 + 1 · 5 + 2).
    CHECK(fixture.Layer(1, BaseLayer).heights[VertexIndex(7, 7)] == 1007);
    CHECK(fixture.Layer(2, BaseLayer).heights[VertexIndex(0, 7)] == 1007);
    CHECK(fixture.Layer(3, BaseLayer).heights[VertexIndex(7, 0)] == 1007);
    CHECK(fixture.Layer(0, BaseLayer).heights[VertexIndex(0, 0)] == 1007);
    // 사각형 밖은 그대로다.
    CHECK(fixture.Layer(1, BaseLayer).heights[VertexIndex(4, 6)] == Flat);
    CHECK(fixture.Layer(0, TopLayer).heights[VertexIndex(0, 0)] == Flat);

    uint16 read[15] = {};
    auto readBack = edit.Value().ReadHeights(BaseLayer, rect, read);
    REQUIRE(readBack);
    CHECK(readBack.Value().skippedVertices == 0);
    for (usize index = 0; index < 15; ++index) {
        CHECK(read[index] == values[index]);
    }

    Array<int32> touched(TerrainAllocator());
    REQUIRE(edit.Value().ComponentsInRect({IntVec2(7, 0), IntVec2(7, 0)}, touched));
    REQUIRE(touched.Size() == 2);
    CHECK(touched[0] == 1 && touched[1] == 2);
    REQUIRE(edit.Value().ComponentsInRect({IntVec2(8, 8), IntVec2(20, 20)}, touched));
    REQUIRE(touched.Size() == 1);
    CHECK(touched[0] == 0);
    REQUIRE(edit.Value().ComponentsInRect({IntVec2(15, 0), IntVec2(20, 3)}, touched));
    CHECK(touched.Size() == 0);
}

// 건너뛴 정점 수: 빈 칸·모서리만 가진 이웃, 읽기는 빈 자리를 바꾸지 않는다, 무작위 묶음에서 무차별
// 참조와 같다.
TEST(TerrainTools_EditDataSkippedVertices) {
    {
        const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(2, 2)};
        EditFixture fixture(cells);
        REQUIRE(fixture.ready);
        TerrainDiscardChangeSink sink;
        auto edit = fixture.Create(sink);
        REQUIRE(edit);
        // (0,0) component 64개 + (14,14)는 (2,2) component의 첫 정점 → 225 − 65.
        const TerrainVertexRect whole{IntVec2(0, 0), IntVec2(14, 14)};
        Array<uint16> out(TerrainAllocator());
        REQUIRE(out.TryResize(225));
        for (uint16& value : out) {
            value = 0xABCD;
        }

        auto read = edit.Value().ReadHeights(BaseLayer, whole, out.View());
        REQUIRE(read);
        CHECK(read.Value().skippedVertices == 160);
        CHECK(out[0] == Flat && out[static_cast<usize>(7 * 15 + 7)] == Flat);
        CHECK(out[static_cast<usize>(8 * 15 + 8)] == 0xABCD);
        CHECK(out[224] == Flat);

        // 모서리 (7, 7)만 왼쪽 위 component가 가진다.
        uint16 corner[4] = {1, 1, 1, 1};
        auto cornerRead =
            edit.Value().ReadHeights(BaseLayer, {IntVec2(7, 7), IntVec2(8, 8)}, corner);
        REQUIRE(cornerRead);
        CHECK(cornerRead.Value().skippedVertices == 3);
        CHECK(corner[0] == Flat && corner[1] == 1 && corner[3] == 1);

        // 빈 자리 쓰기 값은 버린다.
        const uint16 written[4] = {5, 6, 7, 8};
        auto write = edit.Value().WriteHeights(BaseLayer, {IntVec2(7, 7), IntVec2(8, 8)}, written);
        REQUIRE(write);
        CHECK(write.Value().skippedVertices == 3);
        CHECK(fixture.Layer(0, BaseLayer).heights[VertexIndex(7, 7)] == 5);
    }

    EditTestRandom random;
    constexpr int32 GridCells = 4;
    constexpr int32 RoundCount = 40;
    constexpr int32 RectsPerRound = 6;
    for (int32 round = 0; round < RoundCount; ++round) {
        IntVec2 cells[MaxComponents];
        usize cellCount = 0;
        for (int32 y = 0; y < GridCells; ++y) {
            for (int32 x = 0; x < GridCells; ++x) {
                if (random.Next() % 2 == 0) {
                    cells[cellCount++] = IntVec2(x - 1, y - 1); // 음수 sectionBase 포함
                }
            }
        }

        EditFixture fixture(Span<const IntVec2>(cells, cellCount));
        REQUIRE(fixture.ready);
        TerrainDiscardChangeSink sink;
        auto edit = fixture.Create(sink);
        REQUIRE(edit);
        constexpr int32 RectRange = GridCells * Size + 4;
        for (int32 attempt = 0; attempt < RectsPerRound; ++attempt) {
            const int32 x0 = static_cast<int32>(random.Next() % RectRange) - Size - 2;
            const int32 y0 = static_cast<int32>(random.Next() % RectRange) - Size - 2;
            const int32 width = 1 + static_cast<int32>(random.Next() % (2 * Size + 3));
            const int32 height = 1 + static_cast<int32>(random.Next() % (2 * Size + 3));
            const TerrainVertexRect rect{IntVec2(x0, y0), IntVec2(x0 + width - 1, y0 + height - 1)};
            Array<uint16> out(TerrainAllocator());
            REQUIRE(out.TryResize(static_cast<usize>(width) * static_cast<usize>(height)));
            auto read = edit.Value().ReadHeights(BaseLayer, rect, out.View());
            REQUIRE(read);
            CHECK(read.Value().skippedVertices ==
                  BruteForceSkipped(Span<const IntVec2>(cells, cellCount), rect));
        }
    }
}

// weight: 0만 쓰면 평면을 안 만들고, 0 아닌 값이면 만들며, 전부 0이 되면 뺀다. 평면 없는 읽기는 0.
TEST(TerrainTools_EditDataWeights) {
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    RecordingSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    const TerrainVertexRect column{IntVec2(7, 0), IntVec2(7, 1)}; // 두 component의 경계
    const uint8 zeros[2] = {0, 0};
    auto zeroWrite = edit.Value().WriteWeights(BaseLayer, Grass, column, zeros);
    REQUIRE(zeroWrite);
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Grass) == nullptr);
    CHECK(fixture.Layer(1, BaseLayer).FindWeights(Grass) == nullptr);
    REQUIRE(sink.count == 2);
    CHECK(!sink.records[0].record.planeExisted && sink.records[0].record.layerInfo == Grass);
    CHECK(sink.records[0].record.plane == TerrainChangePlane::Weights);

    const uint8 painted[2] = {200, 0};
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Grass, column, painted));
    const TerrainEditLayerWeights* left = fixture.Layer(0, BaseLayer).FindWeights(Grass);
    const TerrainEditLayerWeights* right = fixture.Layer(1, BaseLayer).FindWeights(Grass);
    REQUIRE(left != nullptr && right != nullptr);
    CHECK(left->weights[VertexIndex(7, 0)] == 200 && right->weights[VertexIndex(0, 0)] == 200);
    CHECK(left->weights[VertexIndex(7, 1)] == 0);

    uint8 read[4] = {9, 9, 9, 9};
    auto readBack =
        edit.Value().ReadWeights(BaseLayer, Grass, {IntVec2(6, 0), IntVec2(7, 1)}, read);
    REQUIRE(readBack);
    CHECK(read[0] == 0 && read[1] == 200 && read[2] == 0 && read[3] == 0);
    uint8 rock[2] = {9, 9};
    REQUIRE(edit.Value().ReadWeights(BaseLayer, Rock, column, rock));
    CHECK(rock[0] == 0 && rock[1] == 0);

    // 다시 0으로 쓰면 두 component 모두 평면이 빠진다. 기록은 평면이 있었다고 한다.
    sink.count = 0;
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Grass, column, zeros));
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Grass) == nullptr);
    CHECK(fixture.Layer(1, BaseLayer).FindWeights(Grass) == nullptr);
    REQUIRE(sink.count == 2);
    CHECK(sink.records[0].record.planeExisted && sink.records[0].values[0] == 200);

    // 다른 칠 layer는 그대로 둔다.
    const uint8 rockValues[2] = {50, 60};
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Rock, column, rockValues));
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Grass, column, painted));
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Grass, column, zeros));
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Rock) != nullptr);
}

// height alpha: Additive layer 거부, 없는 평면은 0으로 읽고 쓰기는 0 평면을 만든다.
TEST(TerrainTools_EditDataHeightAlpha) {
    const IntVec2 cells[] = {IntVec2(0, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    RecordingSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    const TerrainVertexRect rect{IntVec2(1, 1), IntVec2(2, 1)};
    uint16 read[2] = {7, 7};
    REQUIRE(edit.Value().ReadHeightAlpha(SplineLayer, rect, read));
    CHECK(read[0] == 0 && read[1] == 0);

    const uint16 alpha[2] = {TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMax),
                             TerrainAlphaCodec::Pack(0.25f, TerrainAlphaCodec::FlagMin)};
    auto additive = edit.Value().WriteHeightAlpha(BaseLayer, rect, alpha);
    CHECK(!additive && additive.Error() == ErrorCode::InvalidArgument);
    CHECK(sink.count == 0);

    REQUIRE(edit.Value().WriteHeightAlpha(SplineLayer, rect, alpha));
    const TerrainEditLayerData& spline = fixture.Layer(0, SplineLayer);
    REQUIRE(spline.heightAlpha.Size() == VertexCount);
    CHECK(spline.heightAlpha[VertexIndex(1, 1)] == alpha[0]);
    CHECK(spline.heightAlpha[VertexIndex(0, 0)] == 0);
    REQUIRE(sink.count == 1);
    CHECK(!sink.records[0].record.planeExisted &&
          sink.records[0].record.plane == TerrainChangePlane::HeightAlpha);
    REQUIRE(edit.Value().ReadHeightAlpha(SplineLayer, rect, read));
    CHECK(read[0] == alpha[0] && read[1] == alpha[1]);
}

// 잠긴·도구 불가 layer, sink 실패(둘째 component에서): 아무것도 바뀌지 않는다.
TEST(TerrainTools_EditDataRejectedWritesChangeNothing) {
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    fixture.layers[1].locked = true;
    fixture.layers[2].supportsEditingTools = false;
    RecordingSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    const TerrainVertexRect rect{IntVec2(6, 0), IntVec2(8, 0)};
    const uint16 heights[3] = {1, 2, 3};
    auto locked = edit.Value().WriteHeights(TopLayer, rect, heights);
    CHECK(!locked && locked.Error() == ErrorCode::InvalidArgument);
    auto tool = edit.Value().WriteHeights(SplineLayer, rect, heights);
    CHECK(!tool && tool.Error() == ErrorCode::InvalidArgument);
    CHECK(sink.count == 0);
    uint16 lockedRead[3] = {};
    REQUIRE(edit.Value().ReadHeights(TopLayer, rect, lockedRead)); // 읽기는 된다
    CHECK(lockedRead[0] == Flat);

    sink.failAt = 1;
    auto failed = edit.Value().WriteHeights(BaseLayer, rect, heights);
    CHECK(!failed && failed.Error() == ErrorCode::Cancelled);
    CHECK(fixture.Layer(0, BaseLayer).heights[VertexIndex(6, 0)] == Flat);
    CHECK(fixture.Layer(0, BaseLayer).heights[VertexIndex(7, 0)] == Flat);
    CHECK(fixture.Layer(1, BaseLayer).heights[VertexIndex(1, 0)] == Flat);

    sink.count = 0;
    const uint8 weights[3] = {10, 20, 30};
    auto failedWeights = edit.Value().WriteWeights(BaseLayer, Grass, rect, weights);
    CHECK(!failedWeights && failedWeights.Error() == ErrorCode::Cancelled);
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Grass) == nullptr);
    CHECK(fixture.Layer(1, BaseLayer).FindWeights(Grass) == nullptr);
}

// 합성 읽기 = 0번부터 고른 layer까지의 TerrainMerge::MergeHeights. 병합 결과 읽기.
TEST(TerrainTools_EditDataCombinedAndMergedReads) {
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    EditTestRandom random;
    for (usize component = 0; component < 2; ++component) {
        for (const Guid& guid : AllLayers) {
            for (uint16& height : fixture.Layer(component, guid).heights) {
                height = static_cast<uint16>(Flat - 2000 + random.Next() % 4000);
            }
        }

        for (uint16& height : fixture.data[component].merged.heights) {
            height = static_cast<uint16>(random.Next());
        }
    }

    // 왼쪽 component의 spline layer에만 alpha 평면(올림·내림 둘 다)을 준다.
    constexpr uint32 AlphaSteps = 5;
    constexpr float AlphaStep = 0.25f;
    TerrainEditLayerData& leftSpline = fixture.Layer(0, SplineLayer);
    REQUIRE(leftSpline.heightAlpha.TryResize(VertexCount));
    for (uint16& alpha : leftSpline.heightAlpha) {
        alpha = TerrainAlphaCodec::Pack(AlphaStep * static_cast<float>(random.Next() % AlphaSteps),
                                        TerrainAlphaCodec::FlagAlphaBlend);
    }

    // 겹친 정점(x = 7)은 작은 sectionBase(왼쪽) 값으로 읽는다.
    TerrainDiscardChangeSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    const TerrainVertexRect rect{IntVec2(0, 0), IntVec2(14, 7)};
    constexpr usize RectCount = 15 * 8;
    for (usize selected = 0; selected < 3; ++selected) {
        uint16 combined[RectCount] = {};
        auto read =
            edit.Value().ReadCombinedHeights(fixture.layers[selected].layerGuid, rect, combined);
        REQUIRE(read);
        for (usize component = 0; component < 2; ++component) {
            TerrainHeightMergeLayer layers[3];
            uint16 zeroAlpha[VertexCount] = {};
            for (usize index = 0; index <= selected; ++index) {
                const TerrainEditLayerState& state = fixture.layers[index];
                const TerrainEditLayerData& data = fixture.Layer(component, state.layerGuid);
                layers[index].heights = data.heights.View();
                layers[index].heightAlpha =
                    data.heightAlpha.IsEmpty()
                        ? Span<const uint16>(zeroAlpha)
                        : Span<const uint16>(data.heightAlpha.Data(), data.heightAlpha.Size());
                layers[index].blendMode = state.heightBlendMode;
                layers[index].alpha = state.heightAlpha;
                layers[index].visible = state.visible;
            }

            uint16 expected[VertexCount] = {};
            REQUIRE(TerrainMerge::MergeHeights(
                Span<const TerrainHeightMergeLayer>(layers, selected + 1), expected));
            for (int32 y = 0; y < Side; ++y) {
                for (int32 x = 0; x < Side; ++x) {
                    const usize at = static_cast<usize>(y) * 15 + component * Size + x;
                    if (component == 1 && x == 0) {
                        continue; // 겹친 정점은 왼쪽 component 값
                    }

                    CHECK(combined[at] == expected[VertexIndex(x, y)]);
                }
            }
        }
    }

    // spline layer(LegacyAlphaBlend): alpha 평면이 있는 왼쪽은 값이 바뀌고, 없는 오른쪽은 0
    // 평면(표지 없음 — 앞 값 그대로)이다.
    uint16 two[RectCount] = {};
    uint16 three[RectCount] = {};
    REQUIRE(edit.Value().ReadCombinedHeights(TopLayer, rect, two));
    REQUIRE(edit.Value().ReadCombinedHeights(SplineLayer, rect, three));
    bool leftChanged = false;
    for (int32 y = 0; y < Side; ++y) {
        for (int32 x = 0; x < 15; ++x) {
            const usize at = static_cast<usize>(y) * 15 + static_cast<usize>(x);
            if (x <= Size) {
                leftChanged = leftChanged || two[at] != three[at];
            } else {
                CHECK(two[at] == three[at]);
            }
        }
    }

    CHECK(leftChanged);

    uint16 merged[RectCount] = {};
    REQUIRE(edit.Value().ReadMergedHeights(rect, merged));
    CHECK(merged[0] == fixture.data[0].merged.heights[0]);
    CHECK(merged[7] == fixture.data[0].merged.heights[VertexIndex(7, 0)]);
    CHECK(merged[8] == fixture.data[1].merged.heights[VertexIndex(1, 0)]);

    TerrainMergedWeights grass;
    grass.layerInfo = Grass;
    REQUIRE(grass.weights.TryResize(VertexCount));
    grass.weights[VertexIndex(3, 2)] = 77;
    REQUIRE(fixture.data[1].merged.weights.TryPushBack(Move(grass)));
    uint8 mergedWeights[RectCount] = {};
    REQUIRE(edit.Value().ReadMergedWeights(Grass, rect, mergedWeights));
    CHECK(mergedWeights[2 * 15 + 10] == 77 && mergedWeights[2 * 15 + 3] == 0);
}

// 겹침 맞춤: 행 우선으로 작은 sectionBase 값으로 맞추고 평면마다 Error 로그, 없는 평면 만들기.
TEST(TerrainTools_EditDataReconcileSharedVertices) {
    EditLogs logs;
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0), IntVec2(0, 1), IntVec2(1, 1)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    // (7, 7) 모서리: 네 component가 모두 다르다 → 기준은 (0, 0) component.
    fixture.Layer(0, BaseLayer).heights[VertexIndex(7, 7)] = 100;
    fixture.Layer(1, BaseLayer).heights[VertexIndex(0, 7)] = 200;
    fixture.Layer(2, BaseLayer).heights[VertexIndex(7, 0)] = 300;
    fixture.Layer(3, BaseLayer).heights[VertexIndex(0, 0)] = 400;
    // 오른쪽 component의 왼쪽 열 한 정점(병합 높이)이 다르다.
    fixture.data[1].merged.heights[VertexIndex(0, 3)] = 9;
    // 작은 쪽에만 있는 weight(0 아님) → 큰 쪽에 평면을 만든다.
    auto grass = fixture.Layer(0, TopLayer).TryAddWeights(Grass, VertexCount);
    REQUIRE(grass);
    grass.Value()->weights[VertexIndex(7, 2)] = 44;
    // 큰 쪽에만 있는 병합 weight → 0으로 맞춘다.
    TerrainMergedWeights rock;
    rock.layerInfo = Rock;
    REQUIRE(rock.weights.TryResize(VertexCount));
    rock.weights[VertexIndex(3, 0)] = 55;
    rock.weights[VertexIndex(3, 1)] = 66; // 경계 아님 — 그대로
    REQUIRE(fixture.data[2].merged.weights.TryPushBack(Move(rock)));

    TerrainDiscardChangeSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);
    auto reconciled = edit.Value().ReconcileSharedVertices("Island");
    REQUIRE(reconciled);
    CHECK(reconciled.Value() == 6);
    CHECK(fixture.Layer(1, BaseLayer).heights[VertexIndex(0, 7)] == 100);
    CHECK(fixture.Layer(2, BaseLayer).heights[VertexIndex(7, 0)] == 100);
    CHECK(fixture.Layer(3, BaseLayer).heights[VertexIndex(0, 0)] == 100);
    CHECK(fixture.data[1].merged.heights[VertexIndex(0, 3)] == Flat);
    const TerrainEditLayerWeights* created = fixture.Layer(1, TopLayer).FindWeights(Grass);
    REQUIRE(created != nullptr);
    CHECK(created->weights[VertexIndex(0, 2)] == 44);
    CHECK(fixture.data[2].merged.weights[0].weights[VertexIndex(3, 0)] == 0);
    CHECK(fixture.data[2].merged.weights[0].weights[VertexIndex(3, 1)] == 66);
    // 로그: 높이 셋(component (7,0)·(0,7)·(7,7) — 기준 (0,0)), weight 하나 / 병합 높이·병합 weight.
    CHECK(logs.Count(LogLevel::Error, ReconcileLayerTemplate) == 4);
    CHECK(logs.Count(LogLevel::Error, ReconcileMergedTemplate) == 2);

    // 다시 부르면 맞출 것이 없다.
    auto again = edit.Value().ReconcileSharedVertices("Island");
    REQUIRE(again);
    CHECK(again.Value() == 0);
}

// RemoveUnusedPaintLayers: 전부 0인 edit layer·병합 weight 평면을 뺀다.
TEST(TerrainTools_EditDataRemoveUnusedPaintLayers) {
    const IntVec2 cells[] = {IntVec2(0, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Layer(0, BaseLayer).TryAddWeights(Grass, VertexCount));
    auto rock = fixture.Layer(0, BaseLayer).TryAddWeights(Rock, VertexCount);
    REQUIRE(rock);
    rock.Value()->weights[5] = 1;
    REQUIRE(fixture.Layer(0, TopLayer).TryAddWeights(Grass, VertexCount));
    TerrainMergedWeights merged;
    merged.layerInfo = Grass;
    REQUIRE(merged.weights.TryResize(VertexCount));
    REQUIRE(fixture.data[0].merged.weights.TryPushBack(Move(merged)));

    TerrainDiscardChangeSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);
    CHECK(edit.Value().RemoveUnusedPaintLayers() == 3);
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Grass) == nullptr);
    CHECK(fixture.Layer(0, BaseLayer).FindWeights(Rock) != nullptr);
    CHECK(fixture.Layer(0, TopLayer).weights.Size() == 0);
    CHECK(fixture.data[0].merged.weights.Size() == 0);
    CHECK(edit.Value().RemoveUnusedPaintLayers() == 0);
}

// 입력 오류는 InvalidArgument다.
TEST(TerrainTools_EditDataRejectInvalidArguments) {
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    TerrainDiscardChangeSink sink;
    auto expectInvalid = [&](const Result<TerrainEditData>& created) {
        CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
    };

    const Span<const TerrainEditComponent> components(fixture.components, 2);
    const Span<const TerrainEditLayerState> layers(fixture.layers);
    expectInvalid(TerrainEditData::Create(8, components, layers, sink));
    expectInvalid(TerrainEditData::Create(15, components, layers, sink)); // data 크기와 다름

    TerrainEditComponent broken[2] = {fixture.components[0], fixture.components[1]};
    broken[1].data = nullptr;
    expectInvalid(TerrainEditData::Create(Size, broken, layers, sink));
    broken[1] = fixture.components[1];
    broken[1].sectionBase = IntVec2(8, 0);
    expectInvalid(TerrainEditData::Create(Size, broken, layers, sink));
    broken[1].sectionBase = IntVec2(0, 0);
    expectInvalid(TerrainEditData::Create(Size, broken, layers, sink));
    broken[1].sectionBase = IntVec2(0x7FFFFFFF / Size * Size, 0);
    expectInvalid(TerrainEditData::Create(Size, broken, layers, sink));

    TerrainEditLayerState badLayers[2] = {fixture.layers[0], fixture.layers[1]};
    badLayers[1].layerGuid = Guid{};
    expectInvalid(TerrainEditData::Create(Size, components, badLayers, sink));
    badLayers[1].layerGuid = BaseLayer;
    expectInvalid(TerrainEditData::Create(Size, components, badLayers, sink));
    badLayers[1].layerGuid = Guid{9, 9}; // component에 없는 layer
    expectInvalid(TerrainEditData::Create(Size, components, badLayers, sink));

    // 편집 원천 Validate 실패는 그 오류 그대로다.
    REQUIRE(fixture.Layer(1, BaseLayer).heights.TryResize(3));
    expectInvalid(TerrainEditData::Create(Size, components, layers, sink));
    REQUIRE(fixture.Layer(1, BaseLayer).heights.TryResize(VertexCount));

    auto edit = TerrainEditData::Create(Size, components, layers, sink);
    REQUIRE(edit);
    uint16 values[4] = {};
    auto reversed = edit.Value().ReadHeights(BaseLayer, {IntVec2(3, 3), IntVec2(2, 3)}, values);
    CHECK(!reversed && reversed.Error() == ErrorCode::InvalidArgument);
    auto shortOut =
        edit.Value().ReadHeights(BaseLayer, {IntVec2(0, 0), IntVec2(2, 1)}, values); // 6 ≠ 4
    CHECK(!shortOut && shortOut.Error() == ErrorCode::InvalidArgument);
    auto unknown = edit.Value().ReadHeights(Guid{9, 9}, {IntVec2(0, 0), IntVec2(1, 1)}, values);
    CHECK(!unknown && unknown.Error() == ErrorCode::InvalidArgument);
    auto unknownCombined =
        edit.Value().ReadCombinedHeights(Guid{9, 9}, {IntVec2(0, 0), IntVec2(1, 1)}, values);
    CHECK(!unknownCombined && unknownCombined.Error() == ErrorCode::InvalidArgument);
    const uint8 weights[4] = {1, 2, 3, 4};
    auto nullInfo =
        edit.Value().WriteWeights(BaseLayer, AssetId{}, {IntVec2(0, 0), IntVec2(1, 1)}, weights);
    CHECK(!nullInfo && nullInfo.Error() == ErrorCode::InvalidArgument);
    Array<int32> touched(TerrainAllocator());
    CHECK(!edit.Value().ComponentsInRect({IntVec2(1, 0), IntVec2(0, 0)}, touched));

    // weight 읽기의 null layerInfo.
    uint8 readWeights[4] = {};
    auto nullRead =
        edit.Value().ReadWeights(BaseLayer, AssetId{}, {IntVec2(0, 0), IntVec2(1, 1)}, readWeights);
    CHECK(!nullRead && nullRead.Error() == ErrorCode::InvalidArgument);
    auto nullMerged =
        edit.Value().ReadMergedWeights(AssetId{}, {IntVec2(0, 0), IntVec2(1, 1)}, readWeights);
    CHECK(!nullMerged && nullMerged.Error() == ErrorCode::InvalidArgument);

    // int32 전체 사각형: 정점 수 2⁶⁴가 넘쳐 0이 되어도 빈 배열을 받아들이지 않는다.
    const TerrainVertexRect whole{
        IntVec2(NumericLimits<int32>::Min(), NumericLimits<int32>::Min()),
        IntVec2(NumericLimits<int32>::Max(), NumericLimits<int32>::Max())};
    auto wholeRead = edit.Value().ReadHeights(BaseLayer, whole, Span<uint16>());
    CHECK(!wholeRead && wholeRead.Error() == ErrorCode::InvalidArgument);
    auto wholeWrite = edit.Value().WriteHeights(BaseLayer, whole, Span<const uint16>());
    CHECK(!wholeWrite && wholeWrite.Error() == ErrorCode::InvalidArgument);
    REQUIRE(edit.Value().ComponentsInRect(whole, touched));
    REQUIRE(touched.Size() == 2);
    CHECK(touched[0] == 0 && touched[1] == 1);
}

namespace {

// 무차별 맞춤 참조의 평면 종류: edit layer마다 다섯(높이·height alpha·Grass weight·Grass weight
// alpha·Rock weight), 그 뒤 병합 다섯(높이·법선 X·법선 Y·Grass·Rock).
constexpr int32 EditLayerHeights = 0;
constexpr int32 EditLayerHeightAlpha = 1;
constexpr int32 EditLayerGrass = 2;
constexpr int32 EditLayerGrassAlpha = 3;
constexpr int32 EditLayerRock = 4;
constexpr int32 EditLayerPlaneKinds = 5;
constexpr int32 EditMergedFirst = 3 * EditLayerPlaneKinds;
constexpr int32 EditMergedHeights = EditMergedFirst;
constexpr int32 EditMergedNormalX = EditMergedFirst + 1;
constexpr int32 EditMergedNormalY = EditMergedFirst + 2;
constexpr int32 EditMergedGrass = EditMergedFirst + 3;
constexpr int32 EditMergedRock = EditMergedFirst + 4;
constexpr int32 EditPlaneKinds = EditMergedFirst + 5;
constexpr uint32 EditMissingAlpha = TerrainAlphaCodec::PackedOpaqueAdditive;
constexpr AssetId EditPaintLayers[] = {Grass, Rock};

const TerrainMergedWeights* EditFindMerged(const TerrainComponentEditData& data,
                                           const AssetId& layerInfo) noexcept {
    for (const TerrainMergedWeights& weights : data.merged.weights) {
        if (weights.layerInfo == layerInfo) {
            return &weights;
        }
    }

    return nullptr;
}

// 평면이 없을 때의 값이다(weight alpha는 alpha 1·더하기, 나머지는 0).
uint32 EditPlaneMissing(int32 kind) noexcept {
    return kind < EditMergedFirst && kind % EditLayerPlaneKinds == EditLayerGrassAlpha
               ? EditMissingAlpha
               : 0;
}

// 높이·법선처럼 늘 있는 평면은 참이다.
bool EditPlanePresent(const TerrainComponentEditData& data, int32 kind) noexcept {
    if (kind >= EditMergedFirst) {
        if (kind == EditMergedGrass || kind == EditMergedRock) {
            return EditFindMerged(data, kind == EditMergedGrass ? Grass : Rock) != nullptr;
        }

        return true;
    }

    const TerrainEditLayerData& layer = *data.FindLayer(AllLayers[kind / EditLayerPlaneKinds]);
    const TerrainEditLayerWeights* grass = layer.FindWeights(Grass);
    switch (kind % EditLayerPlaneKinds) {
    case EditLayerHeightAlpha:
        return !layer.heightAlpha.IsEmpty();
    case EditLayerGrass:
        return grass != nullptr;
    case EditLayerGrassAlpha:
        return grass != nullptr && !grass->alpha.IsEmpty();
    case EditLayerRock:
        return layer.FindWeights(Rock) != nullptr;
    default:
        return true;
    }
}

uint32 EditPlaneValue(const TerrainComponentEditData& data, int32 kind, usize vertex) noexcept {
    if (!EditPlanePresent(data, kind)) {
        return EditPlaneMissing(kind);
    }

    if (kind >= EditMergedFirst) {
        switch (kind) {
        case EditMergedHeights:
            return data.merged.heights[vertex];
        case EditMergedNormalX:
            return data.merged.normalX[vertex];
        case EditMergedNormalY:
            return data.merged.normalY[vertex];
        default:
            return EditFindMerged(data, kind == EditMergedGrass ? Grass : Rock)->weights[vertex];
        }
    }

    const TerrainEditLayerData& layer = *data.FindLayer(AllLayers[kind / EditLayerPlaneKinds]);
    switch (kind % EditLayerPlaneKinds) {
    case EditLayerHeights:
        return layer.heights[vertex];
    case EditLayerHeightAlpha:
        return layer.heightAlpha[vertex];
    case EditLayerGrass:
        return layer.FindWeights(Grass)->weights[vertex];
    case EditLayerGrassAlpha:
        return layer.FindWeights(Grass)->alpha[vertex];
    default:
        return layer.FindWeights(Rock)->weights[vertex];
    }
}

// 작은 값 범위(같은 값·0·기본값이 자주 나오게)로 평면을 채우고, 선택 평면은 무작위로 둔다.
bool EditFillRandomPlanes(TerrainComponentEditData& data, EditTestRandom& random) noexcept {
    constexpr uint32 ValueRange = 3;
    constexpr uint16 OtherAlpha = EditMissingAlpha - 4;
    auto small = [&random]() noexcept { return random.Next() % ValueRange; };
    for (const Guid& guid : AllLayers) {
        TerrainEditLayerData& layer = *data.FindLayer(guid);
        for (uint16& height : layer.heights) {
            height = static_cast<uint16>(Flat + small());
        }

        if (random.Next() % 2 == 0) {
            if (!layer.heightAlpha.TryResize(VertexCount)) {
                return false;
            }

            for (uint16& alpha : layer.heightAlpha) {
                alpha = static_cast<uint16>(small() == 0 ? small() : 0);
            }
        }

        if (random.Next() % 2 == 0) {
            auto grass = layer.TryAddWeights(Grass, VertexCount);
            if (!grass) {
                return false;
            }

            for (uint8& weight : grass.Value()->weights) {
                weight = static_cast<uint8>(small());
            }

            if (random.Next() % 2 == 0) {
                if (!grass.Value()->alpha.TryResize(VertexCount)) {
                    return false;
                }

                for (uint16& alpha : grass.Value()->alpha) {
                    alpha = small() == 0 ? OtherAlpha : static_cast<uint16>(EditMissingAlpha);
                }
            }
        }

        if (random.Next() % 3 == 0) {
            auto rock = layer.TryAddWeights(Rock, VertexCount);
            if (!rock) {
                return false;
            }

            for (uint8& weight : rock.Value()->weights) {
                weight = static_cast<uint8>(small() == 0 ? 1 : 0);
            }
        }
    }

    for (uint16& height : data.merged.heights) {
        height = static_cast<uint16>(Flat + small());
    }

    if (!data.merged.normalX.TryResize(VertexCount) ||
        !data.merged.normalY.TryResize(VertexCount)) {
        return false;
    }

    for (usize vertex = 0; vertex < VertexCount; ++vertex) {
        data.merged.normalX[vertex] = static_cast<uint8>(small());
        data.merged.normalY[vertex] = static_cast<uint8>(small());
    }

    for (const AssetId& layerInfo : EditPaintLayers) {
        if (random.Next() % 2 != 0) {
            continue;
        }

        TerrainMergedWeights merged;
        merged.layerInfo = layerInfo;
        if (!merged.weights.TryResize(VertexCount)) {
            return false;
        }

        for (uint8& weight : merged.weights) {
            weight = static_cast<uint8>(small() == 0 ? small() : 0);
        }

        if (!data.merged.weights.TryPushBack(Move(merged))) {
            return false;
        }
    }

    return true;
}

// 행 우선(y 먼저, 그다음 x)으로 작은가.
bool EditCellLess(IntVec2 left, IntVec2 right) noexcept {
    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

} // namespace

// 무작위 묶음(음수 칸 포함)의 모든 평면을 정점마다 "그 정점을 가진 component 가운데 sectionBase가
// 행 우선으로 가장 작은 것"의 원래 값과 비교한다. L·T·TL·TR 모서리, 평면 만들기(없는 값은 0,
// weight alpha는 alpha 1·더하기), 대상에만 있는 평면을 기본값으로 맞추기, 맞춘 수를 모두 본다.
TEST(TerrainTools_EditDataReconcileMatchesBruteForce) {
    EditLogs logs;
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    constexpr int32 Trials = 40;
    constexpr int32 GridSide = 4;
    constexpr int32 GridOffset = 2;
    EditTestRandom random;
    for (int32 trial = 0; trial < Trials; ++trial) {
        IntVec2 cells[MaxComponents];
        usize count = 0;
        for (int32 y = 0; y < GridSide; ++y) {
            for (int32 x = 0; x < GridSide; ++x) {
                if (random.Next() % 3 != 0) {
                    cells[count] = IntVec2(x - GridOffset, y - GridOffset);
                    ++count;
                }
            }
        }

        if (count == 0) {
            continue;
        }

        EditFixture fixture(Span<const IntVec2>(cells, count));
        REQUIRE(fixture.ready);
        for (usize component = 0; component < count; ++component) {
            REQUIRE(EditFillRandomPlanes(fixture.data[component], random));
        }

        auto slot = [](usize component, int32 kind, usize vertex) noexcept {
            return (component * EditPlaneKinds + static_cast<usize>(kind)) * VertexCount + vertex;
        };

        Array<uint32> original(TerrainAllocator());
        Array<uint8> presentBefore(TerrainAllocator());
        REQUIRE(original.TryResize(count * EditPlaneKinds * VertexCount));
        REQUIRE(presentBefore.TryResize(count * EditPlaneKinds));
        for (usize component = 0; component < count; ++component) {
            for (int32 kind = 0; kind < EditPlaneKinds; ++kind) {
                presentBefore[component * EditPlaneKinds + static_cast<usize>(kind)] =
                    EditPlanePresent(fixture.data[component], kind) ? 1 : 0;
                for (usize vertex = 0; vertex < VertexCount; ++vertex) {
                    original[slot(component, kind, vertex)] =
                        EditPlaneValue(fixture.data[component], kind, vertex);
                }
            }
        }

        TerrainDiscardChangeSink sink;
        auto edit = fixture.Create(sink);
        REQUIRE(edit);
        auto reconciled = edit.Value().ReconcileSharedVertices("Grid");
        REQUIRE(reconciled);

        usize expectedFixes = 0;
        for (usize component = 0; component < count; ++component) {
            const IntVec2 cell = cells[component];
            for (int32 kind = 0; kind < EditPlaneKinds; ++kind) {
                bool needsPlane = false;
                for (int32 y = 0; y < Side; ++y) {
                    for (int32 x = 0; x < Side; ++x) {
                        // 정점을 가진 component 가운데 행 우선으로 가장 작은 것.
                        const int32 globalX = cell.x * Size + x;
                        const int32 globalY = cell.y * Size + y;
                        usize owner = component;
                        for (usize other = 0; other < count; ++other) {
                            const IntVec2 base(cells[other].x * Size, cells[other].y * Size);
                            const bool contains = globalX >= base.x && globalX <= base.x + Size &&
                                                  globalY >= base.y && globalY <= base.y + Size;
                            if (contains && EditCellLess(cells[other], cells[owner])) {
                                owner = other;
                            }
                        }

                        const usize ownerVertex = VertexIndex(globalX - cells[owner].x * Size,
                                                              globalY - cells[owner].y * Size);
                        const uint32 expected = original[slot(owner, kind, ownerVertex)];
                        const uint32 before = original[slot(component, kind, VertexIndex(x, y))];
                        expectedFixes += before != expected ? 1 : 0;
                        needsPlane = needsPlane || expected != EditPlaneMissing(kind);
                        CHECK(EditPlaneValue(fixture.data[component], kind, VertexIndex(x, y)) ==
                              expected);
                    }
                }

                // 평면은 원래 있었거나 기본값과 다른 기대값이 있을 때만 있다(Grass weight 평면은
                // 그 alpha 때문에도 생긴다).
                if (kind < EditMergedFirst && kind % EditLayerPlaneKinds == EditLayerGrass) {
                    continue;
                }

                const bool before =
                    presentBefore[component * EditPlaneKinds + static_cast<usize>(kind)] != 0;
                CHECK(EditPlanePresent(fixture.data[component], kind) == (before || needsPlane));
            }
        }

        CHECK(reconciled.Value() == expectedFixes);
        auto again = edit.Value().ReconcileSharedVertices("Grid");
        REQUIRE(again);
        CHECK(again.Value() == 0);
    }
}

// ComponentsInRect·ReadHeights: 무작위 묶음·사각형(작은 것은 칸마다 찾기, 큰 것은 모든 component
// 보기)을 무차별 참조(정점 범위 겹침·행 우선 순서, 겹친 정점은 가장 작은 sectionBase 값, 없는
// 정점은 그대로)와 비교한다.
TEST(TerrainTools_EditDataComponentsInRectMatchesBruteForce) {
    constexpr int32 Trials = 200;
    constexpr int32 GridSide = 6;
    constexpr int32 GridOffset = 3;
    constexpr uint32 SmallSpan = 3 * Size;
    constexpr uint32 LargeSpan = 12 * Size;
    constexpr uint32 StartRange = (GridSide + 1) * Size;
    constexpr uint16 Untouched = 0x1234;
    EditTestRandom random;
    for (int32 trial = 0; trial < Trials; ++trial) {
        IntVec2 cells[MaxComponents];
        usize count = 0;
        for (int32 y = 0; y < GridSide && count < MaxComponents; ++y) {
            for (int32 x = 0; x < GridSide && count < MaxComponents; ++x) {
                if (random.Next() % 3 == 0) {
                    cells[count] = IntVec2(x - GridOffset, y - GridOffset);
                    ++count;
                }
            }
        }

        EditFixture fixture(Span<const IntVec2>(cells, count));
        REQUIRE(fixture.ready);
        for (usize component = 0; component < count; ++component) {
            for (uint16& height : fixture.Layer(component, BaseLayer).heights) {
                height = static_cast<uint16>(random.Next());
            }
        }

        TerrainDiscardChangeSink sink;
        auto edit = fixture.Create(sink);
        REQUIRE(edit);
        const uint32 span = trial % 2 == 0 ? SmallSpan : LargeSpan;
        const int32 low = -GridOffset * Size - Size;
        const IntVec2 min(low + static_cast<int32>(random.Next() % StartRange),
                          low + static_cast<int32>(random.Next() % StartRange));
        const IntVec2 max(min.x + static_cast<int32>(random.Next() % span),
                          min.y + static_cast<int32>(random.Next() % span));
        Array<int32> touched(TerrainAllocator());
        REQUIRE(edit.Value().ComponentsInRect({min, max}, touched));

        int32 expected[MaxComponents];
        usize expectedCount = 0;
        for (usize component = 0; component < count; ++component) {
            const IntVec2 base(cells[component].x * Size, cells[component].y * Size);
            if (base.x <= max.x && base.x + Size >= min.x && base.y <= max.y &&
                base.y + Size >= min.y) {
                expected[expectedCount] = static_cast<int32>(component);
                ++expectedCount;
            }
        }

        for (usize index = 1; index < expectedCount; ++index) {
            for (usize back = index; back > 0; --back) {
                if (!EditCellLess(cells[static_cast<usize>(expected[back])],
                                  cells[static_cast<usize>(expected[back - 1])])) {
                    break;
                }

                const int32 swapped = expected[back];
                expected[back] = expected[back - 1];
                expected[back - 1] = swapped;
            }
        }

        REQUIRE(touched.Size() == expectedCount);
        for (usize index = 0; index < expectedCount; ++index) {
            CHECK(touched[index] == expected[index]);
        }

        const usize width = static_cast<usize>(max.x - min.x + 1);
        const usize height = static_cast<usize>(max.y - min.y + 1);
        Array<uint16> read(TerrainAllocator());
        REQUIRE(read.TryResize(width * height));
        for (uint16& value : read) {
            value = Untouched;
        }

        auto readBack = edit.Value().ReadHeights(BaseLayer, {min, max}, read.View());
        REQUIRE(readBack);
        usize skipped = 0;
        for (int32 y = min.y; y <= max.y; ++y) {
            for (int32 x = min.x; x <= max.x; ++x) {
                const usize at =
                    static_cast<usize>(y - min.y) * width + static_cast<usize>(x - min.x);
                usize owner = count;
                for (usize component = 0; component < count; ++component) {
                    const IntVec2 base(cells[component].x * Size, cells[component].y * Size);
                    const bool contains =
                        x >= base.x && x <= base.x + Size && y >= base.y && y <= base.y + Size;
                    if (contains &&
                        (owner == count || EditCellLess(cells[component], cells[owner]))) {
                        owner = component;
                    }
                }

                if (owner == count) {
                    ++skipped;
                    CHECK(read[at] == Untouched);
                    continue;
                }

                const usize vertex =
                    VertexIndex(x - cells[owner].x * Size, y - cells[owner].y * Size);
                CHECK(read[at] == fixture.Layer(owner, BaseLayer).heights[vertex]);
            }
        }

        CHECK(readBack.Value().skippedVertices == skipped);
    }
}

// 쓰기 세부: 첫 기록에서 sink 실패, 음수 sectionBase 왕복, 일부 component에만 있는 height alpha
// 평면, 한 component에만 0 아닌 weight, alpha 평면이 있는 weight 평면은 0이어도 남는다.
TEST(TerrainTools_EditDataWriteDetails) {
    const IntVec2 cells[] = {IntVec2(-1, -1), IntVec2(0, -1), IntVec2(-1, 0), IntVec2(0, 0)};
    EditFixture fixture(cells);
    REQUIRE(fixture.ready);
    // (−1, −1) component의 spline layer에만 height alpha 평면, Base layer Rock weight에 alpha 평면.
    REQUIRE(fixture.Layer(0, SplineLayer).heightAlpha.TryResize(VertexCount));
    for (uint16& alpha : fixture.Layer(0, SplineLayer).heightAlpha) {
        alpha = 5;
    }

    auto rock = fixture.Layer(3, BaseLayer).TryAddWeights(Rock, VertexCount);
    REQUIRE(rock);
    REQUIRE(rock.Value()->alpha.TryResize(VertexCount));
    for (uint16& alpha : rock.Value()->alpha) {
        alpha = TerrainAlphaCodec::Pack(0.5f, TerrainAlphaCodec::FlagAlphaBlend);
    }

    RecordingSink sink;
    auto edit = fixture.Create(sink);
    REQUIRE(edit);

    // 첫 기록에서 실패: 아무것도 바뀌지 않는다.
    const TerrainVertexRect cross{IntVec2(-3, -3), IntVec2(3, 3)};
    constexpr usize CrossCount = 7 * 7;
    uint16 heights[CrossCount];
    EditTestRandom random;
    for (uint16& height : heights) {
        height = static_cast<uint16>(random.Next());
    }

    sink.failAt = 0;
    auto failed = edit.Value().WriteHeights(BaseLayer, cross, heights);
    CHECK(!failed && failed.Error() == ErrorCode::Cancelled);
    CHECK(sink.count == 1);
    for (usize component = 0; component < 4; ++component) {
        for (const uint16 height : fixture.Layer(component, BaseLayer).heights) {
            CHECK(height == Flat);
        }
    }

    // 음수 sectionBase를 걸친 왕복: 네 component에 쓰고 그대로 읽는다.
    sink.failAt = -1;
    sink.count = 0;
    auto written = edit.Value().WriteHeights(BaseLayer, cross, heights);
    REQUIRE(written);
    CHECK(written.Value().skippedVertices == 0);
    CHECK(sink.count == 4);
    uint16 readBack[CrossCount] = {};
    REQUIRE(edit.Value().ReadHeights(BaseLayer, cross, readBack));
    for (usize index = 0; index < CrossCount; ++index) {
        CHECK(readBack[index] == heights[index]);
    }

    // 지형 정점 (0, 0)은 네 component의 모서리다: 모두 같은 값이다.
    const uint16 corner = heights[3 * 7 + 3];
    CHECK(fixture.Layer(0, BaseLayer).heights[VertexIndex(Size, Size)] == corner);
    CHECK(fixture.Layer(1, BaseLayer).heights[VertexIndex(0, Size)] == corner);
    CHECK(fixture.Layer(2, BaseLayer).heights[VertexIndex(Size, 0)] == corner);
    CHECK(fixture.Layer(3, BaseLayer).heights[VertexIndex(0, 0)] == corner);

    // height alpha: 평면이 있는 component는 그대로 쓰고, 없는 component에는 0 평면을 만든다.
    sink.count = 0;
    const TerrainVertexRect row{IntVec2(-2, -1), IntVec2(1, -1)};
    const uint16 alpha[4] = {11, 12, 13, 14};
    REQUIRE(edit.Value().WriteHeightAlpha(SplineLayer, row, alpha));
    REQUIRE(sink.count == 2); // y = −1은 위 두 component에만 있다
    CHECK(sink.records[0].record.componentIndex == 0 && sink.records[0].record.planeExisted);
    CHECK(sink.records[0].values[0] == 5);
    CHECK(sink.records[1].record.componentIndex == 1 && !sink.records[1].record.planeExisted);
    CHECK(sink.records[1].values[0] == 0);
    const TerrainEditLayerData& topRight = fixture.Layer(1, SplineLayer);
    REQUIRE(topRight.heightAlpha.Size() == VertexCount);
    CHECK(topRight.heightAlpha[VertexIndex(0, Size - 1)] == 13);
    CHECK(topRight.heightAlpha[VertexIndex(1, Size - 1)] == 14);
    CHECK(topRight.heightAlpha[VertexIndex(2, Size - 1)] == 0);
    CHECK(fixture.Layer(0, SplineLayer).heightAlpha[VertexIndex(Size - 2, Size - 1)] == 11);
    CHECK(fixture.Layer(0, SplineLayer).heightAlpha[VertexIndex(0, 0)] == 5);

    // weight: 왼쪽 component에만 0 아닌 값 → 오른쪽에는 평면을 만들지 않는다.
    sink.count = 0;
    const TerrainVertexRect line{IntVec2(-2, 2), IntVec2(2, 2)};
    const uint8 weights[5] = {10, 20, 0, 0, 0};
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Grass, line, weights));
    REQUIRE(sink.count == 2);
    CHECK(!sink.records[0].record.planeExisted && !sink.records[1].record.planeExisted);
    const TerrainEditLayerWeights* left = fixture.Layer(2, BaseLayer).FindWeights(Grass);
    REQUIRE(left != nullptr);
    CHECK(left->weights[VertexIndex(Size - 2, 2)] == 10 &&
          left->weights[VertexIndex(Size, 2)] == 0);
    CHECK(fixture.Layer(3, BaseLayer).FindWeights(Grass) == nullptr);

    // alpha 평면이 있는 weight 평면은 0으로 써도, 안 쓰는 칠 layer 빼기에도 남는다.
    const TerrainVertexRect block{IntVec2(0, 0), IntVec2(1, 0)};
    const uint8 zeros[2] = {0, 0};
    REQUIRE(edit.Value().WriteWeights(BaseLayer, Rock, block, zeros));
    const TerrainEditLayerWeights* kept = fixture.Layer(3, BaseLayer).FindWeights(Rock);
    REQUIRE(kept != nullptr);
    CHECK(kept->alpha.Size() == VertexCount);
    CHECK(edit.Value().RemoveUnusedPaintLayers() == 0);
    CHECK(fixture.Layer(3, BaseLayer).FindWeights(Rock) != nullptr);
}

} // namespace rocks::test::terrain_edit_data_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
