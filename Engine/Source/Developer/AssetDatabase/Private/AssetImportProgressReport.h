#pragma once

#include "AssetImportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Progress/ProgressCounter.h>
#include <Progress/ProgressScope.h>

namespace rocks {

namespace asset_database_detail {

// 임포터 실행 하나의 진행 보고다(7.1절 28 A2m 3항). 임포터가 안에서 여는 구간은 이 구간을 채운다.
// 스택 객체다(ProgressScope 계약).
class ImportProgressReport {
public:
    ImportProgressReport() noexcept : scope_(1.0) {
        scope_.EnterStep(1.0);
    }

    Result<void> Report(uint64 done, uint64 total) noexcept {
        if (done > total || done < done_ || (started_ && total != total_)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!started_) {
            started_ = true;
            total_ = total;
            if (auto made = scope_.MakeCounter(total)) {
                counter_ = rocks::Move(made.Value());
            } else {
                Log::Warning(LogAssetImport,
                             "The import progress could not be counted ({Error}); the import runs "
                             "without it",
                             ErrorCodeName(made.Error()));
            }
        }

        if (done > done_) {
            counter_.Add(done - done_);
            done_ = done;
        }

        return scope_.CheckCancelled();
    }

private:
    ProgressScope scope_;
    // scope_보다 먼저 놓는다.
    ProgressCounter counter_;
    uint64 total_ = 0;
    uint64 done_ = 0;
    bool started_ = false;
};

} // namespace asset_database_detail

} // namespace rocks
