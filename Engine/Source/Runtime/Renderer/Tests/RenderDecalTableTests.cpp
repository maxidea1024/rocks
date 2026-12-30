#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <RenderData/RenderDecalDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderDecalTable.h>
#include <TestSupport/Test.h>
#include <string.h>

// RS7d1a 시험이다(Docs/Design/Renderer 30.5절): 장면 decal 표(제거 → 추가 → 값 교체, 계약 위반
// 무시·계수·Error 로그, 다시 추가는 새 generation만)와 장면 변경 목록에서 Renderer가 적용하는
// 순서(반사 capture 뒤)다.
using namespace rocks;

namespace render_decal_table_tests_file {

using render::RenderDecalAdd;
using render::RenderDecalDesc;
using render::RenderDecalId;
using render::RenderDecalTable;
using render::RenderDecalUpdate;
using render::SceneChangeList;

namespace {

// double 양의 무한대 bit다(IEEE 754).
constexpr uint64 DoubleInfinityBits = 0x7FF0000000000000ull;

const char ViolationTemplate[] =
    "Render decal {Command} ignored for decal {Index}:{Generation}: {Reason}";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TemplateCapture capture;
    LogSystem logs;
};

RenderDecalId Decal(uint32 index, uint32 generation = 1) noexcept {
    return RenderDecalId{SlotHandle{index, generation}};
}

RenderDecalDesc Sorted(int32 sortOrder) noexcept {
    RenderDecalDesc desc;
    desc.sortOrder = sortOrder;
    return desc;
}

void Apply(RenderDecalTable& table, const SceneChangeList& changes) noexcept {
    CHECK(table.Reserve(changes).IsOk());
    table.Apply(changes);
}

} // namespace

// 추가·값 교체·제거와 다시 추가(새 generation만), 계약 위반(이미 산 index, 오래된 generation,
// 유한하지 않은 행렬, 음수 fade, 죽은 id 갱신·제거)은 무시하고 세며 Error를 남긴다. 기본 desc는 UE
// 기본값이다.
TEST(Renderer_DecalTableApplies) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderDecalTable table(allocator);

    const RenderDecalDesc defaults;
    CHECK(defaults.fadeScreenSize == render::DefaultDecalFadeScreenSize && !defaults.fading &&
          defaults.visible && defaults.decalColor.x == 1.0f && defaults.decalColor.w == 1.0f &&
          defaults.material.IsNull() && RenderDecalTable::ValidateDesc(defaults) == nullptr);

    const RenderDecalAdd adds[] = {{Decal(0), Sorted(5)}, {Decal(2), Sorted(-1)}};
    SceneChangeList first;
    first.decalAdds = adds;
    Apply(table, first);
    CHECK(table.LiveCount() == 2 && table.IsRowAlive(0) && !table.IsRowAlive(1) &&
          table.IsRowAlive(2) && table.RowCount() == 3);
    CHECK(table.Desc(2).sortOrder == -1 && table.IdOf(2) == Decal(2));

    const RenderDecalUpdate updates[] = {{Decal(0), Sorted(7)}};
    SceneChangeList second;
    second.decalUpdates = updates;
    Apply(table, second);
    CHECK(table.Find(Decal(0)) != nullptr && table.Find(Decal(0))->sortOrder == 7);

    // 음수 지연·화면 크기 문턱은 받고(이미 그만큼 지난 fade), 음수 지속만 거부한다.
    RenderDecalDesc early;
    early.fadeStartDelay = -1.0;
    early.fadeInStartDelay = -1.0;
    early.fadeScreenSize = -0.5;
    CHECK(RenderDecalTable::ValidateDesc(early) == nullptr);
    RenderDecalDesc negativeIn;
    negativeIn.fadeInDuration = -1.0;
    CHECK(RenderDecalTable::ValidateDesc(negativeIn) != nullptr);

    RenderDecalDesc infinite;
    infinite.decalToWorld.At(3, 0) = platform::BitCast<double>(DoubleInfinityBits);
    RenderDecalDesc negative;
    negative.fadeDuration = -1.0;
    const RenderDecalAdd bad[] = {{Decal(0, 2), Sorted(0)},
                                  {Decal(1, 0), Sorted(0)},
                                  {Decal(3), infinite},
                                  {Decal(4), negative}};
    const RenderDecalUpdate badUpdates[] = {{Decal(1), Sorted(0)}};
    const RenderDecalId badRemoves[] = {Decal(5)};
    SceneChangeList third;
    third.decalAdds = bad;
    third.decalUpdates = badUpdates;
    third.decalRemoves = badRemoves;
    Apply(table, third);
    CHECK(table.ContractViolations() == 6 && table.LiveCount() == 2);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 6);

    // 제거 뒤 같은 index는 새 generation으로만 다시 들어온다.
    const RenderDecalId removes[] = {Decal(0)};
    const RenderDecalAdd readd[] = {{Decal(0, 2), Sorted(3)}};
    SceneChangeList fourth;
    fourth.decalRemoves = removes;
    fourth.decalAdds = readd;
    Apply(table, fourth);
    CHECK(table.LiveCount() == 2 && table.Find(Decal(0, 2)) != nullptr &&
          table.Find(Decal(0, 1)) == nullptr && table.Desc(0).sortOrder == 3);
}

} // namespace render_decal_table_tests_file
