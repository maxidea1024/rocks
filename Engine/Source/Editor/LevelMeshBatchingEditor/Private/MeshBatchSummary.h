#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct MeshBatchReport;

} // namespace rocks

namespace rocks::editor {

// 묶기 여러 번의 결과를 모은 것이다(Docs/Design/RocksStrata 58.4절 — 알림 하나가 된다).
struct MeshBatchSummary {
    explicit MeshBatchSummary(Allocator& allocator) noexcept
        : created(allocator), firstFailure(allocator) {
    }

    // 성공한 묶기 하나를 센다.
    void Add(const MeshBatchReport& report) noexcept;
    // 실패 하나를 센다. 첫 실패의 이름과 까닭만 남긴다. 로그는 부르는 쪽이 남긴다.
    // nothingToBatch는 원본에 묶을 메시가 없었다는 뜻이다.
    void AddFailure(StringView name, ErrorCode error,
                    AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None,
                    bool nothingToBatch = false) noexcept;

    // 새로 쓴 묶음, 이미 같아 쓰지 않은 묶음, 실패한 묶음의 수다.
    uint32 updated = 0;
    uint32 upToDate = 0;
    uint32 failed = 0;
    // 묶지 못하고 남긴 메시 컴포넌트의 수다(까닭은 묶기 도구가 로그에 남긴다).
    uint32 leftOut = 0;
    // 사용자가 도중에 그만두었다.
    bool cancelled = false;
    // 새로 만든 묶음 prefab의 이름이다(만들지 않았으면 빈다).
    String created;
    String firstFailure;
    ErrorCode firstError = ErrorCode::None;
    AssetDiagnosticCode firstDiagnostic = AssetDiagnosticCode::None;
    bool firstHasNothingToBatch = false;
};

} // namespace rocks::editor
