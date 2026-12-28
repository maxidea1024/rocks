#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RenderLightmapTexelTable.h>
#include <TestSupport/Test.h>

// 라이트맵 texel 상태 테이블의 시험이다(Docs/Design/Ignis 14.19.6절): 셰이더가 읽는 배치, 틀린
// 목록, 버퍼의 상한.
using namespace rocks;

namespace render_lightmap_texel_table_tests_file {

using render::RenderLightmapAtlasId;
using render::RenderLightmapTexelMarks;
using render::RenderLightmapTexelTable;
using render::SceneChangeList;

constexpr char OverflowWarning[] =
    "Lightmap texel marks need more than {Limit} KiB; the last atlases are shown as unknown";

class OverflowLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.messageTemplate == StringView(OverflowWarning) ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

RenderLightmapTexelMarks Marks(uint32 slot, uint32 width, uint32 height,
                               Span<const uint32> words) noexcept {
    RenderLightmapTexelMarks marks;
    marks.atlas = RenderLightmapAtlasId{SlotHandle{slot, 1}};
    marks.width = width;
    marks.height = height;
    marks.words = words;
    return marks;
}

bool Send(RenderLightmapTexelTable& table, Span<const RenderLightmapTexelMarks> list) noexcept {
    SceneChangeList changes;
    changes.lightmapTexelMarksChanged = true;
    changes.lightmapTexelMarks = list;
    if (!table.Reserve(changes)) {
        return false;
    }

    table.Apply(changes);
    return true;
}

// 칸 수, 칸마다 {첫 낱말, 크기}, 상태의 순서다. 목록에 없는 번호의 칸은 0이다.
TEST(RenderLightmapTexelTable_LayoutMatchesTheShader) {
    SystemAllocator allocator;
    RenderLightmapTexelTable table(allocator);
    CHECK((table.Words().IsEmpty() && table.Revision() == 0u));
    // 5 × 2 = 10 texel은 낱말 둘이고, 8 × 1은 하나다.
    const uint32 wide[] = {0x11112222u, 0x33u};
    const uint32 flat[] = {0x12345012u};
    const RenderLightmapTexelMarks list[] = {Marks(3, 5, 2, wide), Marks(1, 8, 1, flat)};
    REQUIRE(Send(table, list));
    CHECK((table.Revision() == 1u && table.ContractViolations() == 0u));
    constexpr uint32 Entries = 4;
    constexpr uint32 FirstMark = 1 + Entries * 2;
    const uint32 expected[] = {Entries,         0,       0,       FirstMark + 2,
                               8u | (1u << 16), 0,       0,       FirstMark,
                               5u | (2u << 16), wide[0], wide[1], flat[0]};
    REQUIRE(table.Words().Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < table.Words().Size(); ++index) {
        CHECK(table.Words()[index] == expected[index]);
    }

    // 표시가 없는 목록은 읽지 않는다.
    SceneChangeList unchanged;
    unchanged.lightmapTexelMarks = list;
    REQUIRE(table.Reserve(unchanged));
    table.Apply(unchanged);
    CHECK(table.Revision() == 1u);

    // 빈 목록은 놓는다.
    REQUIRE(Send(table, {}));
    CHECK((table.Words().IsEmpty() && table.Revision() == 2u));
}

// 하나라도 틀리면 목록을 통째로 무시하고 앞의 것을 둔다.
TEST(RenderLightmapTexelTable_WrongListIsIgnored) {
    SystemAllocator allocator;
    RenderLightmapTexelTable table(allocator);
    const uint32 word[] = {0x22222222u, 0u};
    const Span<const uint32> one(word, 1);
    const RenderLightmapTexelMarks good = Marks(0, 8, 1, one);
    REQUIRE(Send(table, Span<const RenderLightmapTexelMarks>(&good, 1)));
    RenderLightmapTexelMarks noAtlas = good;
    noAtlas.atlas = {};
    const RenderLightmapTexelMarks wrong[] = {
        noAtlas,
        Marks(render::RenderIdIndexLimit, 8, 1, one),
        Marks(1, 0, 1, one),
        Marks(1, 8, 0, one),
        Marks(1, render::RenderLightmapTexelMaxSize + 1, 1, one),
        Marks(1, 8, 1, Span<const uint32>(word, 2)),
        Marks(1, 9, 1, one),
        // 칸만으로 상한을 넘는다.
        Marks(render::RenderIdIndexLimit - 1, 8, 1, one),
    };
    uint64 violations = 0;
    for (const RenderLightmapTexelMarks& marks : wrong) {
        const RenderLightmapTexelMarks list[] = {good, marks};
        REQUIRE(Send(table, list));
        ++violations;
        CHECK(table.ContractViolations() == violations);
    }

    CHECK((table.Revision() == 1u && table.Words().Size() == 4u && table.Words()[0] == 1u));
}

// 상한을 넘는 atlas부터는 싣지 않는다. 그 칸은 0이라 화면에서 "모름"이고, 경고는 한 번이다.
TEST(RenderLightmapTexelTable_DropsAtlasesOverTheLimit) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    OverflowLogCapture capture;
    LogSystem logs(allocator, config);
    REQUIRE((logs.Start() && logs.AddSink(capture)));
    LogInstallScope installed(logs);
    // 한 변이 상한인 atlas 하나가 버퍼의 상한과 같은 크기라, 머리말 때문에 들어가지 않는다.
    constexpr uint32 Side = render::RenderLightmapTexelMaxSize;
    constexpr uint64 Words = render::RenderLightmapTexelWordCount(Side, Side);
    static_assert(Words * sizeof(uint32) == RenderLightmapTexelTable::MaxBytes);
    Array<uint32> large(allocator);
    REQUIRE(large.TryResize(static_cast<usize>(Words)));
    const uint32 small[] = {0x44444444u};
    const RenderLightmapTexelMarks list[] = {
        Marks(0, 8, 1, small), Marks(1, Side, Side, large.View()), Marks(2, 8, 1, small)};
    RenderLightmapTexelTable table(allocator);
    REQUIRE((Send(table, list) && Send(table, list)));
    CHECK((table.ContractViolations() == 0u && table.Revision() == 2u));
    REQUIRE(table.Words().Size() == 8u);
    CHECK((table.Words()[0] == 3u && table.Words()[1] == 7u && table.Words()[7] == small[0]));
    CHECK((table.Words()[3] == 0u && table.Words()[5] == 0u));
    (void)logs.Pump();
    CHECK(capture.warnings == 1u);
}

// 장치의 typed 버퍼 원소 한도가 작으면 그만큼만 싣는다. 0은 무시하고, 한도가 커도
// MaxElements까지다.
TEST(RenderLightmapTexelTable_FollowsTheDeviceLimit) {
    SystemAllocator allocator;
    const uint32 words[] = {0x11111111u, 0x22222222u};
    const RenderLightmapTexelMarks list[] = {Marks(0, 16, 1, words), Marks(1, 16, 1, words)};
    // 머리말 낱말 하나, 칸 둘(낱말 넷), 상태 둘씩이다.
    constexpr uint32 Whole = 1 + 2 * 2 + 2 * 2;
    RenderLightmapTexelTable table(allocator);
    table.SetMaxElements(Whole);
    table.SetMaxElements(0);
    REQUIRE(Send(table, list));
    REQUIRE(table.Words().Size() == Whole);
    CHECK((table.Words()[1] == 5u && table.Words()[3] == 7u));

    table.SetMaxElements(Whole - 1);
    REQUIRE(Send(table, list));
    REQUIRE(table.Words().Size() == Whole - 2);
    CHECK((table.Words()[1] == 5u && table.Words()[3] == 0u));

    table.SetMaxElements(NumericLimits<uint32>::Max());
    REQUIRE(Send(table, list));
    CHECK(table.Words().Size() == Whole);
    CHECK(table.ContractViolations() == 0u);
}

} // namespace render_lightmap_texel_table_tests_file
