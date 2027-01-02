#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Plume/PlumePortSpawnEntry.h>

namespace rocks {

// 채널 원소 하나의 이번 step 생성 수와 배율이다(UE FNDIDataChannelRead_EmitterSpawnInfo — Docs/
// Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 처음 값은 수 0·배율
// 1이다(PUD590).
struct ChannelSpawnCount {
    uint32 count = 0;
    float scale = 1.0f;
};

// 합친 생성 실행의 exec 번호 구간 하나다(UE 2의 거듭제곱 칸 표의 한 칸 — 12.15.7절).
// - execStart·length: 이 구간의 첫 exec 번호와 길이다(구간은 exec 차례로 잇닿는다).
// - spawnStart: 구간 첫 입자의 그 원소 안 번호(NDC Spawn Index)다.
// - element: 원소 번호다.
struct ChannelSpawnRange {
    uint32 execStart = 0;
    uint32 length = 0;
    uint32 spawnStart = 0;
    int32 element = 0;
};

// GetNDCSpawnData 답 하나다(찾지 못하면 셋 다 −1).
struct ChannelSpawnLookup {
    int32 element = -1;
    int32 spawnIndex = -1;
    int32 spawnCount = -1;
};

// 읽기 포트의 이미터 하나에 대한 이번 step 생성 표다(UE FNDIDataChannelRead_EmitterInstanceData —
// 12.15.7절). step마다 Reset으로 원소 수만큼 채우고, 생성 함수가 Counts를 바꾸고, 묶음의
// AppendSpawns 때 Finish가 항목을 낸다. 합친 항목이면 실행 앞에 BuildTable이 잘린 실제 수로 exec →
// 원소 표를 만든다.
//
// 표 차례는 UE와 같다(32768부터 1까지 칸마다 원소 차례). 원소 안 번호는 칸마다 그 원소가 앞 칸에서
// 만든 수 + 칸 안 번호다. 수가 65536 이상인 원소의 32768 칸이 여럿이면 UE는 둘째 칸부터 원소 안
// 번호를 0부터 다시 세는데(RC:1480–1505 — 칸 번호를 더하지 않음), 여기서는 이어 센다(PUD601).
//
// 스레드: 읽기 포트 인스턴스 데이터처럼 묶음 소유 스레드와 RequiresSerial VM 함수가 바꾼다.
class ROCKS_ENGINEPLUME_API ChannelEmitterSpawns {
public:
    explicit ChannelEmitterSpawns(Allocator& allocator) noexcept;

    // 원소 elements개를 수 0·배율 1로 둔다(표·항목도 비운다). 오류: OutOfMemory.
    Result<void> Reset(usize elements) noexcept;

    // 원소마다 수·배율이다(Reset 뒤 원소 수 크기).
    Span<ChannelSpawnCount> Counts() noexcept {
        return counts_.View();
    }

    // 원소마다 최종 수(수 × 배율을 자름 — NaN·음수 0, int32 최대에서 멈춤, UE RH:246–250)를 정하고
    // 항목을 out에 더한다. perElement면 수가 0보다 큰 원소마다 항목(spawn group = 원소 번호),
    // 아니면 합친 항목 하나(spawn group 0, 합은 int32 최대에서 멈춤)다. 합친 항목이면 표 자리를
    // 잡고 자르지 않은 수로 표를 만든다. 오류: OutOfMemory(더한 항목은 그대로 — 부르는 쪽이 버린다).
    Result<void> Finish(bool perElement, uint32 source, Array<PlumePortSpawnEntry>& out) noexcept;

    // 합친 실행이 실제로 만들 actual개로 표를 다시 만든다(원소 차례로 앞 원소부터 채워 자른다 —
    // 12.15.7절). 자리는 Finish가 잡았으므로 할당하지 않는다.
    void BuildTable(uint32 actual) noexcept;

    // 합친 실행의 exec 번호 하나의 답이다(범위 밖이면 −1 셋).
    ChannelSpawnLookup Find(int32 exec) const noexcept;

    // 원소 element의 최종 수다(범위 밖이면 0).
    uint32 Final(usize element) const noexcept;

private:
    Array<ChannelSpawnCount> counts_;
    Array<uint32> finals_;
    // 합친 실행의 원소마다 실제 수(BuildTable이 자른 값)다.
    Array<uint32> actual_;
    Array<ChannelSpawnRange> ranges_;
    uint32 total_ = 0;
};

} // namespace rocks
