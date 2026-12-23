#include "OidnFilterSet.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace OidnFilterSet_cpp {

// OIDN이 그림을 조각내는 기준이다(MiB). 조각 경계가 값에 드러나므로 기계의 메모리와 관계없이
// 고정한다.
constexpr int MaxFilterMemoryMiB = 2048;
constexpr uint64 BytesPerMiB = uint64{1} << 20;
// 반복 하나를 나누는 조각 수의 상한이다. 조각마다 취소를 확인한다.
constexpr usize MaxLoopPieces = 64;

} // namespace OidnFilterSet_cpp

OidnFilterSet::~OidnFilterSet() {
    for (const Entry& entry : filters_) {
        oidnReleaseFilter(entry.filter);
    }

    if (device_ != nullptr) {
        oidnReleaseDevice(device_);
    }
}

ErrorCode OidnFilterSet::Open() noexcept {
    device_ = oidnNewDevice(OIDN_DEVICE_TYPE_CPU);
    if (device_ == nullptr) {
        return TakeError();
    }

    oidnSetDeviceParallelFor(device_, &SplitLoop, this);
    oidnCommitDevice(device_);
    return TakeError();
}

ErrorCode OidnFilterSet::TakeError() const noexcept {
    switch (oidnGetDeviceError(device_, nullptr)) {
    case OIDN_ERROR_NONE:
        // 장치가 없는데 이유도 없으면 만들지 못한 것이다.
        return device_ != nullptr ? ErrorCode::None : ErrorCode::DependencyFailed;
    case OIDN_ERROR_OUT_OF_MEMORY:
        return ErrorCode::OutOfMemory;
    default:
        return ErrorCode::DependencyFailed;
    }
}

void OidnFilterSet::SplitLoop(void* context, size_t count, void* body, OIDNParallelForBody run) {
    auto& self = *static_cast<OidnFilterSet*>(context);
    if (self.splitter_ == nullptr) {
        run(body, 0, count);
        return;
    }

    // 앞의 반복이 그만둔 뒤에는 남은 계산이 쓸모없다.
    if (self.splitError_ != ErrorCode::None) {
        return;
    }

    const usize pieces = math::Min(static_cast<usize>(count), OidnFilterSet_cpp::MaxLoopPieces);
    self.splitError_ = self.splitter_->ForEach(pieces, [&](usize piece) noexcept {
        run(body, count * piece / pieces, count * (piece + 1) / pieces);
        return ErrorCode::None;
    });
}

OidnFilterSet::Entry* OidnFilterSet::FindOrAdd(const OidnImage& image) noexcept {
    Entry* oldest = nullptr;
    for (Entry& entry : filters_) {
        if (entry.width == image.width && entry.height == image.height &&
            entry.directional == image.directional) {
            return &entry;
        }

        oldest = oldest == nullptr || entry.lastUse < oldest->lastUse ? &entry : oldest;
    }

    if (filters_.Size() == MaxFilters) {
        Discard(oldest);
    }

    Entry added;
    added.filter = oidnNewFilter(device_, "RTLightmap");
    if (added.filter == nullptr) {
        return nullptr;
    }

    added.width = image.width;
    added.height = image.height;
    added.directional = image.directional;
    oidnSetFilterBool(added.filter, "directional", image.directional);
    oidnSetFilterInt(added.filter, "maxMemoryMB", OidnFilterSet_cpp::MaxFilterMemoryMiB);
    filters_.PushBack(added);
    return &filters_[filters_.Size() - 1];
}

void OidnFilterSet::Discard(Entry* entry) noexcept {
    oidnReleaseFilter(entry->filter);
    *entry = filters_[filters_.Size() - 1];
    (void)filters_.PopBack();
}

ErrorCode OidnFilterSet::Prepare(const OidnImage& image, Entry*& out) noexcept {
    Entry* entry = FindOrAdd(image);
    if (entry == nullptr) {
        const ErrorCode error = TakeError();
        return error != ErrorCode::None ? error : ErrorCode::DependencyFailed;
    }

    // 크기가 같고 자리만 바뀐 그림은 필터를 다시 만들지 않는다.
    for (const char* name : {"color", "output"}) {
        oidnSetSharedFilterImage(entry->filter, name, image.pixels, OIDN_FORMAT_FLOAT3, image.width,
                                 image.height, 0, 0, 0);
    }

    oidnCommitFilter(entry->filter);
    if (const ErrorCode error = TakeError(); error != ErrorCode::None) {
        Discard(entry);
        return error;
    }

    entry->lastUse = ++useCount_;
    if (entry->bytes == 0) {
        entry->bytes = static_cast<uint64>(oidnGetFilterInt(entry->filter, "memoryMB")) *
                       OidnFilterSet_cpp::BytesPerMiB;
        peakBytes_ = math::Max(peakBytes_, entry->bytes);
    }

    out = entry;
    return TakeError();
}

ErrorCode OidnFilterSet::Measure(uint32 width, uint32 height, uint64& bytes) noexcept {
    // 필터를 만들 때는 그림의 크기만 보고 값은 읽지 않는다.
    Vec3 unread;
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        Entry* entry = nullptr;
        error = Prepare(OidnImage{&unread, width, height, false}, entry);
        bytes = error == ErrorCode::None ? entry->bytes : 0;
    });
    return error;
}

ErrorCode OidnFilterSet::Run(const OidnImage& image, BakeWorkSplitter& splitter) noexcept {
    ErrorCode error = ErrorCode::None;
    splitError_ = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        // 필터를 만드는 일은 나누지 않는다. 도중에 취소하면 장치가 남겨 두는 가중치가 덜
        // 만들어진다.
        Entry* entry = nullptr;
        error = Prepare(image, entry);
        if (error != ErrorCode::None) {
            return;
        }

        splitter_ = &splitter;
        oidnExecuteFilter(entry->filter);
        splitter_ = nullptr;
        error = TakeError();
    });
    return splitError_ != ErrorCode::None ? splitError_ : error;
}

} // namespace rocks::ignis
