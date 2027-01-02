#include <EnginePlume/ChannelEmitterSpawns.h>

#include <Base/NumericLimits.h>

// 채널 읽기 포트 이미터 생성 표다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절 — UE NiagaraDataInterfaceDataChannelRead.cpp
// PostStageTick RC:820–897, GetNDCSpawnData RC:1430–1520).
namespace rocks {

namespace {

// 가장 큰 칸(2¹⁵)과 칸 수다(UE 16칸).
constexpr uint32 SpawnBucketShift = 15;
constexpr uint32 SpawnBucketCount = 16;

uint32 SpawnFinal(const ChannelSpawnCount& entry) noexcept {
    const float value = static_cast<float>(entry.count) * entry.scale;
    if (!(value > 0.0f)) {
        return 0; // NaN·음수·0
    }

    constexpr float Max = static_cast<float>(NumericLimits<int32>::Max());
    return value >= Max ? static_cast<uint32>(NumericLimits<int32>::Max())
                        : static_cast<uint32>(value);
}

} // namespace

ChannelEmitterSpawns::ChannelEmitterSpawns(Allocator& allocator) noexcept
    : counts_(allocator), finals_(allocator), actual_(allocator), ranges_(allocator) {
}

Result<void> ChannelEmitterSpawns::Reset(usize elements) noexcept {
    counts_.Clear();
    finals_.Clear();
    actual_.Clear();
    ranges_.Clear();
    total_ = 0;
    if (auto resized = counts_.TryResize(elements); !resized) {
        return resized;
    }

    return Result<void>::Success();
}

Result<void> ChannelEmitterSpawns::Finish(bool perElement, uint32 source,
                                          Array<PlumePortSpawnEntry>& out) noexcept {
    finals_.Clear();
    actual_.Clear();
    ranges_.Clear();
    total_ = 0;
    if (auto resized = finals_.TryResize(counts_.Size()); !resized) {
        return resized;
    }

    uint64 sum = 0;
    usize nonzero = 0;
    for (usize element = 0; element < counts_.Size(); ++element) {
        const uint32 spawn = SpawnFinal(counts_[element]);
        finals_[element] = spawn;
        sum += spawn;
        nonzero += spawn > 0 ? 1 : 0;
        if (perElement && spawn > 0) {
            PlumePortSpawnEntry entry;
            entry.source = source;
            entry.element = static_cast<int32>(element);
            entry.count = static_cast<int32>(spawn);
            entry.spawnGroup = static_cast<int32>(element);
            if (auto pushed = out.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    if (perElement || sum == 0) {
        return Result<void>::Success();
    }

    // 자른 수로 다시 만들 때 칸이 늘 수 있어(32768 → 32767은 15칸) 원소마다 16칸 자리를 잡는다.
    if (auto resized = actual_.TryResize(counts_.Size()); !resized) {
        return resized;
    }

    if (auto reserved = ranges_.TryReserve(nonzero * SpawnBucketCount); !reserved) {
        return reserved;
    }

    const uint64 cap = static_cast<uint64>(NumericLimits<int32>::Max());
    PlumePortSpawnEntry entry;
    entry.source = source;
    entry.element = -1;
    entry.count = static_cast<int32>(sum > cap ? cap : sum);
    entry.spawnGroup = 0;
    if (auto pushed = out.TryPushBack(entry); !pushed) {
        return pushed;
    }

    BuildTable(static_cast<uint32>(entry.count));
    return Result<void>::Success();
}

void ChannelEmitterSpawns::BuildTable(uint32 actual) noexcept {
    ranges_.Clear();
    total_ = 0;
    if (actual_.Size() != finals_.Size()) {
        return; // Finish가 합친 항목을 내지 않았다
    }

    uint32 remaining = actual;
    for (usize element = 0; element < finals_.Size(); ++element) {
        const uint32 take = finals_[element] < remaining ? finals_[element] : remaining;
        actual_[element] = take;
        remaining -= take;
    }

    uint32 cursor = 0;
    for (uint32 bucket = 0; bucket < SpawnBucketCount; ++bucket) {
        const uint32 size = (1u << SpawnBucketShift) >> bucket;
        for (usize element = 0; element < actual_.Size(); ++element) {
            const uint32 count = actual_[element];
            ChannelSpawnRange range;
            range.element = static_cast<int32>(element);
            range.execStart = cursor;
            if (bucket == 0) {
                // 32768 칸 여럿은 UE에서도 잇닿는다(원소 차례 안에서 칸을 연달아 더함).
                range.length = (count >> SpawnBucketShift) << SpawnBucketShift;
                range.spawnStart = 0;
            } else {
                range.length = (count & size) != 0 ? size : 0;
                range.spawnStart = count & ~(2u * size - 1u);
            }

            if (range.length == 0) {
                continue;
            }

            (void)ranges_.TryPushBack(range); // Finish가 원소마다 16칸 자리를 잡았다
            cursor += range.length;
        }
    }

    total_ = cursor;
}

ChannelSpawnLookup ChannelEmitterSpawns::Find(int32 exec) const noexcept {
    ChannelSpawnLookup lookup;
    if (exec < 0 || static_cast<uint32>(exec) >= total_ || ranges_.IsEmpty()) {
        return lookup;
    }

    const uint32 at = static_cast<uint32>(exec);
    usize low = 0;
    usize high = ranges_.Size();
    while (high - low > 1) {
        const usize middle = low + (high - low) / 2;
        if (ranges_[middle].execStart <= at) {
            low = middle;
        } else {
            high = middle;
        }
    }

    const ChannelSpawnRange& range = ranges_[low];
    lookup.element = range.element;
    lookup.spawnIndex = static_cast<int32>(range.spawnStart + (at - range.execStart));
    lookup.spawnCount = static_cast<int32>(actual_[static_cast<usize>(range.element)]);
    return lookup;
}

uint32 ChannelEmitterSpawns::Final(usize element) const noexcept {
    return element < finals_.Size() ? finals_[element] : 0;
}

} // namespace rocks
