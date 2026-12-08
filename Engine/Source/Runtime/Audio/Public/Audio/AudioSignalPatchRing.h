#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

// 신호 버스 patch 링이다(Docs/Design/AudioSystem 3.57.44절 f7d — UE Audio::FPatchInput·
// FPatchOutput). 믹서 RT와 그래프 생성기 사이 SPSC 링: 쓰는 쪽 하나·읽는 쪽 하나, interleaved
// float(frame × 채널). TryCreate만 할당하고 나머지는 무할당·무잠금이다.
//
// 사용 예:
//   auto ring = AudioSignalPatchRing::TryCreate(allocator, 2, capacityFrames);
//   (void)ring.Value()->Write(view.channels, view.channelCount, frames);   // 쓰는 쪽
//   const uint32 got = ring.Value()->Read(targets, 2, frames);            // 읽는 쪽
//
// 스레드: Write·WriteSilence는 쓰는 쪽 하나, Read·Discard·NoteUnderrun은 읽는 쪽 하나가 부른다.
// 계수·AvailableFrames는 어느 스레드든 읽는다.
namespace rocks::audio {

class ROCKS_AUDIO_API AudioSignalPatchRing {
public:
    // channels(1–8)·capacityFrames(> 0)의 링을 만든다. 오류: 범위 밖 InvalidArgument, 할당 실패.
    static Result<UniquePtr<AudioSignalPatchRing>> TryCreate(Allocator& allocator, uint32 channels,
                                                             uint32 capacityFrames) noexcept;

    explicit AudioSignalPatchRing(Allocator& allocator) noexcept : samples_(allocator) {
    }

    uint32 Channels() const noexcept {
        return channels_;
    }

    uint32 CapacityFrames() const noexcept {
        return capacity_;
    }

    // frames를 모두 넣는다. sources는 sourceChannels개 채널(null 채널은 무음)이고 링보다 적으면
    // 남는 링 채널은 0, 많으면 버린다. 자리가 모자라면 아무것도 넣지 않고 dropped를 올린 뒤
    // 거짓이다.
    bool Write(const float* const* sources, uint32 sourceChannels, uint32 frames) noexcept;

    // interleaved data(frames × channels — channels는 링 채널과 같아야 한다)를 모두 넣는다. 자리가
    // 모자라면 Write와 같다(아무것도 넣지 않고 거짓). 마이크 입력(3.57.45절)이 쓴다.
    bool WriteInterleaved(const float* data, uint32 channels, uint32 frames) noexcept;

    // 무음 frames를 넣는다(자리가 모자라면 Write와 같다).
    bool WriteSilence(uint32 frames) noexcept;

    // 최대 frames를 꺼내 targets(targetChannels개 — 링보다 많으면 남는 채널은 0)에 쓴다. 꺼낸 frame
    // 수다(targets의 그 뒤는 건드리지 않는다).
    uint32 Read(float* const* targets, uint32 targetChannels, uint32 frames) noexcept;

    // 최대 frames를 꺼내 버린다. 꺼낸 frame 수다.
    uint32 Discard(uint32 frames) noexcept;

    // 읽는 쪽이 모자랐음을 센다.
    void NoteUnderrun() noexcept;

    // 읽을 수 있는 frame 수다. 어느 스레드에서든 읽을 수 있다(읽는 사이 쓰는 쪽·읽는 쪽이 진행해도
    // 용량 이하다 — 읽기 위치를 먼저 읽는다).
    uint32 AvailableFrames() const noexcept;

    // 넣지 못한 Write 수·모자란 읽기 수다(누계).
    uint64 Dropped() const noexcept;
    uint64 Underruns() const noexcept;

private:
    bool Reserve(uint32 frames, uint64& write) noexcept;

    Array<float> samples_;
    uint32 channels_ = 0;
    uint32 capacity_ = 0;
    uint64 written_ = 0;
    uint64 read_ = 0;
    uint64 dropped_ = 0;
    uint64 underruns_ = 0;
};

} // namespace rocks::audio
