#include "TextureStreamerLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

// 장치 메모리의 상한과, 장치가 텍스처를 만들지 못했을 때의 일이다(Docs/Design/TextureStreaming
// 5.10.5절).
namespace rocks {

namespace {

// failures번 이어서 실패한 뒤 쉬는 Tick 수다. 30, 60, 120이고 그 뒤로는 늘지 않는다.
constexpr uint32 RestTicksAfter(uint32 failures) noexcept {
    constexpr uint32 FirstRestTicks = 30;
    constexpr uint32 MaxDoublings = 2;
    return FirstRestTicks << math::Min(failures - 1, MaxDoublings);
}

} // namespace

// ---- 상한 ----

streaming::StreamingRoom TextureStreamer::PlannedRoom() const noexcept {
    return {.shareBytes = streaming::StreamingShare(settings_, nonStreamingBytes_, deviceBytes_),
            .temporaryBytes = settings_.temporaryBytes};
}

streaming::StreamingRoom TextureStreamer::Room() const noexcept {
    return pressure_.Limit(PlannedRoom());
}

uint64 TextureStreamer::MemoryCeiling() const noexcept {
    // 제한이 없는 풀은 가장 큰 값이므로 넘치지 않게 더한다.
    const streaming::StreamingRoom room = Room();
    return room.shareBytes +
           math::Min(room.temporaryBytes, NumericLimits<uint64>::Max() - room.shareBytes);
}

// ---- 실패 ----

void TextureStreamer::NoteDeviceFull(uint32 index, const streaming::MipTransferResult& result,
                                     uint32 generation) noexcept {
    ++deviceMemoryFailures_;
    if (pressure_.NoteFailure(result.liveBytes, generation)) {
        Log::Warning(LogTextureStreamer,
                     "The graphics device ran out of memory with {Bytes} bytes of streamed "
                     "textures; texture streaming stays below that for a while",
                     pressure_.CeilingBytes());
    }

    TextureRow& row = textures_.ElementAt(index);
    if (!row.shortage.listed) {
        row.shortage.listed = true;
        (void)shortTextures_.TryPushBack(StreamedTextureId{textures_.HandleAt(index)});
    }

    if (result.targetMips > row.residentMips) {
        NoteGrowthFailure(index, result.targetMips);
    } else {
        NoteShrinkFailure(row, result.targetMips);
    }
}

void TextureStreamer::NoteGrowthFailure(uint32 index, uint32 targetMips) noexcept {
    TextureRow& row = textures_.ElementAt(index);
    MemoryShortage& shortage = row.shortage;
    const uint32 known = shortage.growthMips;
    shortage.growthMips = known != 0 ? math::Min(known, targetMips) : targetMips;
    ++shortage.growthFailures;
    shortage.growthRest = RestTicksAfter(shortage.growthFailures);
    if (shortage.growthFailures < MaxGrowthFailures) {
        return;
    }

    // 내릴 것이 더 없다. 계속 하면 Full 사용자가 끝없이 기다리고 파일을 계속 읽는다.
    if (targetMips <= FixedTarget(row)) {
        const bool optional = row.residentMips >= RequiredMips(row);
        shortage.stopsOptional = optional;
        shortage.stopsFixed = !optional;
        row.optionalFailed = row.optionalFailed || optional;
        row.fixedFailed = row.fixedFailed || !optional;
        // 상한을 올릴 때까지 다시 하지 않으므로 기다릴 것이 없다.
        shortage.growthRest = 0;
    }

    ReportChange(index, ErrorCode::OutOfMemory);
    Log::Warning(LogTextureStreamer,
                 "Texture {Asset} stays at {Resident} mips: the graphics device has no memory for "
                 "{Target}; it is tried again when the limit rises",
                 row.desc.asset, row.residentMips, targetMips);
}

void TextureStreamer::NoteShrinkFailure(TextureRow& row, uint32 targetMips) noexcept {
    MemoryShortage& shortage = row.shortage;
    shortage.shrinkFailures += shortage.shrinkFailures != NumericLimits<uint32>::Max() ? 1u : 0u;
    shortage.shrinkRest = RestTicksAfter(shortage.shrinkFailures);
    isShrinkStuck_ = true;
    if (targetMips == row.desc.plan.residentTailMips && !tailFailureLogged_) {
        tailFailureLogged_ = true;
        Log::Error(LogTextureStreamer,
                   "The graphics device has no memory even for the {Target} smallest mips of "
                   "texture {Asset}; no texture can grow until it can shrink",
                   targetMips, row.desc.asset);
    }
}

void TextureStreamer::ForgetShortage(TextureRow& row) noexcept {
    MemoryShortage& shortage = row.shortage;
    row.fixedFailed = row.fixedFailed && !shortage.stopsFixed;
    row.optionalFailed = row.optionalFailed && !shortage.stopsOptional;
    shortage = {.listed = shortage.listed};
}

void TextureStreamer::ForgetShrinkFailure(TextureRow& row) noexcept {
    row.shortage.shrinkFailures = 0;
    row.shortage.shrinkRest = 0;
}

void TextureStreamer::SettleShortage(TextureRow& row) noexcept {
    tailFailureLogged_ = false;
    ForgetShrinkFailure(row);
    MemoryShortage& shortage = row.shortage;
    // 더 작은 목표가 된 것은 실패한 크기가 된다는 뜻이 아니다. 수를 지우면 끝없이 되풀이한다.
    if (row.residentMips >= shortage.growthMips) {
        shortage.growthMips = 0;
        shortage.growthFailures = 0;
        shortage.growthRest = 0;
    }
}

streaming::TextureMemoryLimit TextureStreamer::MemoryLimitOf(const TextureRow& row) noexcept {
    const MemoryShortage& shortage = row.shortage;
    // 못 하는 크기에 계획이 예산을 주지 않게 한다. 그러지 않으면 올리지 못할 텍스처가 다른 텍스처의
    // 자리를 쥐고 있다. 그만둔 크기보다 작은 것은 쉰 뒤에 해 본다.
    streaming::TextureMemoryLimit limit;
    if (shortage.growthRest != 0) {
        limit.maxMips = row.residentMips;
    } else if (shortage.growthFailures >= MaxGrowthFailures) {
        limit.maxMips = shortage.growthMips - 1;
    }

    limit.shrinksToTail = shortage.shrinkFailures != 0;
    return limit;
}

// ---- 되돌리기 ----

void TextureStreamer::StepShortages() noexcept {
    const bool raised = pressure_.Tick(PlannedRoom());
    // 계획의 몫이 바뀌었다.
    changeSerial_ += raised ? 1u : 0u;
    memoryRests_ = 0;
    usize kept = 0;
    for (usize position = 0; position < shortTextures_.Size(); ++position) {
        const StreamedTextureId id = shortTextures_[position];
        TextureRow* row = textures_.Find(id.slot);
        if (row == nullptr) {
            continue;
        }

        MemoryShortage& shortage = row->shortage;
        if (raised) {
            ForgetShortage(*row);
            UpdateTarget(id.slot.index);
        }

        // 내림은 쉬는 동안에도 계획이 요구하고 있으므로 때가 되면 저절로 나간다.
        shortage.shrinkRest -= shortage.shrinkRest != 0 ? 1u : 0u;
        if (shortage.growthRest != 0 && --shortage.growthRest == 0) {
            // 계획이 다시 그 크기를 요구하게 한다.
            MarkTexture(id.slot.index);
        }

        memoryRests_ += shortage.growthRest != 0 ? 1u : 0u;
        shortage.listed = shortage.growthFailures != 0 || shortage.shrinkFailures != 0;
        if (shortage.listed) {
            shortTextures_[kept++] = id;
        }
    }

    (void)shortTextures_.TryResize(kept);
}

void TextureStreamer::FindStuckShrinks() noexcept {
    isShrinkStuck_ = false;
    for (const StreamedTextureId id : shortTextures_) {
        TextureRow* row = textures_.Find(id.slot);
        if (row == nullptr || row->shortage.shrinkFailures == 0) {
            continue;
        }

        // 보는 곳이 바뀌어 지금 크기가 필요해졌거나, 모든 mip을 바라게 되어 계획에서 빠졌으면 내릴
        // 까닭이 없다.
        bool wanted = false;
        if (row->planned) {
            auto residency = planner_.FindResidency(row->planHandle);
            wanted = residency && residency.Value().budgetedMips < row->residentMips;
        }

        if (wanted) {
            isShrinkStuck_ = true;
        } else {
            ForgetShrinkFailure(*row);
            MarkTexture(id.slot.index);
        }
    }
}

bool TextureStreamer::CheckDeviceLost() noexcept {
    if (!deviceLost_ && device_.IsLost()) {
        deviceLost_ = true;
        Log::Error(LogTextureStreamer,
                   "The graphics device was lost; texture streaming stops until it is created "
                   "again");
    }

    return deviceLost_;
}

} // namespace rocks
