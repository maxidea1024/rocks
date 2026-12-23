#pragma once

#include <Core/Containers/InlineArray.h>
#include <Core/Error.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <OpenImageDenoise/oidn.h>

#include "OidnImage.h"

namespace rocks::ignis {

// OIDN 장치 하나와 그 필터들이다(Docs/Design/Ignis 14.15.6절). 필터를 만드는 일이 비싸므로 크기와
// 종류마다 하나씩 MaxFilters개까지 남기고, 넘으면 오래 쓰지 않은 것부터 버린다.
//
// 스레드: 한 번에 한 스레드가 쓴다. 안쪽의 반복은 Run이 받은 splitter로 나눈다. OIDN은 스레드를
// 만들지 않는다.
//
// 예:
//   OidnFilterSet filters;
//   if (const ErrorCode error = filters.Open(); error != ErrorCode::None) { return error; }
//   const ErrorCode error = filters.Run(OidnImage{pixels.Data(), 128, 64, false}, splitter);
class OidnFilterSet {
public:
    static constexpr uint32 MaxFilters = 8;

    OidnFilterSet() noexcept = default;
    ~OidnFilterSet();
    OidnFilterSet(const OidnFilterSet&) = delete;
    OidnFilterSet& operator=(const OidnFilterSet&) = delete;

    // 장치를 만든다. 다른 함수보다 먼저 한 번 부른다.
    ErrorCode Open() noexcept;

    // 이 크기의 필터를 만들어 두고 그 필터가 쓰는 메모리(byte)를 알려준다.
    ErrorCode Measure(uint32 width, uint32 height, uint64& bytes) noexcept;

    // 그림의 잡음을 줄인다.
    //
    // 실패: OutOfMemory, DependencyFailed(OIDN의 오류), splitter의 오류(취소 등). 실패한 그림의
    // 값은 정해지지 않는다.
    ErrorCode Run(const OidnImage& image, BakeWorkSplitter& splitter) noexcept;

    // 만든 필터 가운데 가장 큰 것이 쓰는 메모리(byte)다. 필터들은 작업 메모리를 함께 쓴다.
    uint64 PeakBytes() const noexcept {
        return peakBytes_;
    }

private:
    struct Entry {
        OIDNFilter filter = nullptr;
        uint32 width = 0;
        uint32 height = 0;
        bool directional = false;
        uint64 lastUse = 0;
        uint64 bytes = 0;
    };

    // image에 맞는 필터를 찾거나 만들어 그 그림을 넣는다.
    ErrorCode Prepare(const OidnImage& image, Entry*& out) noexcept;
    // 만들지 못하면 null이다.
    Entry* FindOrAdd(const OidnImage& image) noexcept;
    void Discard(Entry* entry) noexcept;
    ErrorCode TakeError() const noexcept;
    static void SplitLoop(void* context, size_t count, void* body, OIDNParallelForBody run);

    OIDNDevice device_ = nullptr;
    InlineArray<Entry, MaxFilters> filters_;
    uint64 useCount_ = 0;
    uint64 peakBytes_ = 0;
    // Run이 거르는 동안의 분할이다. 없으면 부른 스레드에서 한다.
    BakeWorkSplitter* splitter_ = nullptr;
    ErrorCode splitError_ = ErrorCode::None;
};

} // namespace rocks::ignis
