#pragma once

#include <NetBotTool/NetSweepRun.h>

// 측정 파일 하나를 끝까지 재는 것이다(Docs/Design/GameNetworking 7.59절).
namespace rocks::net {

struct NetSweepDesc {
    const NetSweepPlan* plan = nullptr;
    // 결과를 쓸 폴더다. 없으면 만들고, 비어 있지 않으면 시작하지 않는다.
    StringView output;
    // 결과에 그대로 적는다. 빈 글이면 적지 않는다.
    StringView commit = {};
    // 띄울 실행 파일의 경로다.
    StringView serverProgram;
    StringView botProgram;
};

// 측정점 하나를 한 번 잰 것이다. 원본은 points 폴더의 "<점>-<run>-<attempt>-<서버>.*"다.
struct NetSweepAttempt {
    uint32 run = 0;
    uint32 attempt = 0;
    NetSweepRunResult result;

    // 값을 쓸 수 있는지다.
    bool IsUsed() const noexcept {
        return (result.verdict == NetSweepVerdict::Measured ||
                result.verdict == NetSweepVerdict::Limit) &&
               !result.numbers.IsEmpty();
    }
};

struct NetSweepPoint {
    uint32 number = 0;
    // 바꾼 축이다. null이면 기준 점이다.
    const NetSweepAxis* axis = nullptr;
    usize index = 0;
    NetSweepValues values{NetAllocator()};
    NetSweepVerdict verdict = NetSweepVerdict::Measured;
    String why{NetAllocator()};
    Array<NetSweepAttempt> attempts{NetAllocator()};
    uint32 usedRuns = 0;
    // 쓴 실행 가운데 예산을 넘긴 것이다.
    uint32 overRuns = 0;
};

// 한계 뒤에 있어 재지 않은 것이다. axis의 first번째부터다.
struct NetSweepSkipped {
    const NetSweepAxis* axis = nullptr;
    usize first = 0;
};

struct NetSweepRecord {
    Array<NetSweepPoint> points{NetAllocator()};
    Array<NetSweepSkipped> skipped{NetAllocator()};
    // 서버가 지표에 적은 것이다.
    String build{NetAllocator()};
    String configuration{NetAllocator()};
    String cpu{NetAllocator()};
    String os{NetAllocator()};
    uint32 logicalProcessors = 0;
    // 시작하기 앞에 기계가 쓰던 core다. 알 수 없으면 NaN이다.
    double idleCpuCores = 0.0;
    // 모든 점을 돌았다.
    bool isFinished = false;
    // 도중에 그만둔 까닭이다.
    StringBuilder<> ended{NetAllocator()};

    // 모든 점이 값이나 한계로 끝났다.
    ROCKS_NETBOTTOOL_API bool IsClean() const noexcept;
};

// 기준 점을 재고, 축마다 적은 차례로 나머지를 잰다. 점이 끝날 때마다 output에 result.json과
// result.md를 새로 쓴다. 점의 실패는 record에 있다. 오류: output이 비어 있지 않으면 AlreadyExists,
// 폴더나 마지막의 결과를 쓰지 못하면 파일의 것,
// OutOfMemory.
//
// 사용 예:
//   NetSweepRecord record;
//   if (auto swept = RunNetSweep(desc, system, record); !swept) { return 1; }
//   return record.IsClean() ? 0 : 1;
ROCKS_NETBOTTOOL_API Result<void> RunNetSweep(const NetSweepDesc& desc, NetSweepSystem& system,
                                              NetSweepRecord& record) noexcept;

// 쓴 실행들의 값이다. 쓴 것이 없거나 알 수 없는 값이면 모두 NaN이다.
struct NetSweepSummary {
    double median = 0.0;
    double least = 0.0;
    double most = 0.0;
};

ROCKS_NETBOTTOOL_API Result<NetSweepSummary> SummarizeNetSweep(const NetSweepPoint& point,
                                                               usize metric) noexcept;

// result.json이다. 오류: out의 것.
ROCKS_NETBOTTOOL_API Result<void> WriteNetSweepJson(const NetSweepDesc& desc,
                                                    const NetSweepRecord& record,
                                                    StringBuilderBase& out) noexcept;

// 사람이 읽는 result.md다. 오류: out의 것.
ROCKS_NETBOTTOOL_API Result<void> WriteNetSweepTable(const NetSweepDesc& desc,
                                                     const NetSweepRecord& record,
                                                     StringBuilderBase& out) noexcept;

} // namespace rocks::net
