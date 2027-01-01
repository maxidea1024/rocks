#pragma once

#include "PlantAssetPlaces.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraphExport/PlantExportItem.h>

namespace rocks::plant {

// 결과 하나에 까닭과 경고를 영어 문장으로 적는다. 내보내는 일을 하는 클래스의 바탕이다.
class PlantExportReport {
protected:
    PlantExportReport(PlantExportItem& item, Allocator& allocator) noexcept
        : item_(item), allocator_(allocator) {
    }

    // 결과가 아니라 실행 전체를 멈추는 오류다.
    static bool StopsRun(ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory || error == ErrorCode::Cancelled;
    }

    // 까닭을 적고 실패한다.
    template <class... Args>
    Result<void> Stop(StringView format, const Args&... args) noexcept {
        StringBuilder text(allocator_);
        if (auto made = text.TryAppendFormat(format, args...); !made) {
            return made;
        }

        if (auto assigned = item_.problem.TryAssign(text.View()); !assigned) {
            return assigned;
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 할당 실패와 취소는 그대로 돌려주고 나머지는 까닭을 적는다.
    Result<void> StopAt(StringView what, StringView path, ErrorCode error,
                        const AssetDiagnostic* diagnostic = nullptr) noexcept;

    // 쓸 수 없는 자리를 까닭으로 적는다.
    Result<void> StopAt(const PlantPlaceProblem& problem) noexcept;

    // done이 실행을 멈출 오류가 아니면 item을 Failed로 적고 성공한다.
    Result<void> Settle(Result<void>&& done, StringView what, StringView path) noexcept;

    template <class... Args>
    Result<void> Warn(StringView format, const Args&... args) noexcept {
        StringBuilder text(allocator_);
        if (auto made = text.TryAppendFormat(format, args...); !made) {
            return made;
        }

        String warning(item_.warnings.GetAllocator());
        if (auto assigned = warning.TryAssign(text.View()); !assigned) {
            return assigned;
        }

        return item_.warnings.TryPushBack(Move(warning));
    }

    PlantExportItem& item_;
    Allocator& allocator_;
};

} // namespace rocks::plant
