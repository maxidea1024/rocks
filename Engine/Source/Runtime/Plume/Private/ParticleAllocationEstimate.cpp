#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Plume/ParticleAllocationEstimate.h>

namespace rocks {

int32 ParticleAllocationEstimate::Report(uint64 reporter, int32 count) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    for (int32 index = 0; index < recordCount_; ++index) {
        Record& record = records_[index];
        if (record.reporter == reporter) {
            if (count > record.count) {
                record.count = count;
                record.updated = ++sequence_;
            }

            return recordCount_;
        }
    }

    int32 slot = recordCount_;
    if (recordCount_ == MaxReports) {
        slot = 0;
        for (int32 index = 1; index < recordCount_; ++index) {
            if (records_[index].updated < records_[slot].updated) {
                slot = index;
            }
        }
    } else {
        ++recordCount_;
    }

    records_[slot] = Record{reporter, count, ++sequence_};
    return recordCount_;
}

void ParticleAllocationEstimate::Forget(uint64 reporter) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    for (int32 index = 0; index < recordCount_; ++index) {
        if (records_[index].reporter == reporter) {
            records_[index] = records_[recordCount_ - 1];
            --recordCount_;
            return;
        }
    }
}

void ParticleAllocationEstimate::Clear() noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    recordCount_ = 0;
}

int32 ParticleAllocationEstimate::Estimate() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    if (recordCount_ == 0) {
        return 0;
    }

    int32 counts[MaxReports] = {};
    for (int32 index = 0; index < recordCount_; ++index) {
        counts[index] = records_[index].count;
    }

    algo::Sort(Span<int32>(counts, static_cast<usize>(recordCount_)),
               [](int32 left, int32 right) noexcept { return left > right; });
    return counts[(recordCount_ - 1) / 2];
}

int32 ParticleAllocationEstimate::ReportCount() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return recordCount_;
}

} // namespace rocks
