#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>

namespace rocks::editor {

// 복구 창 행 하나다(Docs/Design/RocksStrata/32-AutosaveShell.ko.md STD144 — 지난 세션이 남긴
// 이어받은 자동 저장 항목). 창은 이 행만 그린다(self-test는 가짜 행으로 보기만 한다).
struct AutosaveRestoreRow {
    explicit AutosaveRestoreRow(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId asset{};
    // 에셋 논리 경로다("/Game/Maps/Main").
    String path;
    // 자동 저장 시각(UTC)이다.
    DateTime savedAt{};
    // 원래 파일이 없는 새 에셋이다(창 상태 글 "New asset").
    bool newAsset = false;
};

// 복구하지 못한 항목 하나다(항목은 pending으로 남아 다음 실행이 다시 묻는다).
struct AutosaveRestoreFailure {
    explicit AutosaveRestoreFailure(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId asset{};
    String path;
    // 열기 오류와 진단 코드다(AutosaveRestoreOutcome).
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};

// ShellAutosave::ApplyRestore 결과다.
struct AutosaveRestoreReport {
    explicit AutosaveRestoreReport(Allocator& allocator) noexcept : failures(allocator) {
    }

    // 연 항목 수다(dirty 패키지로 열렸다).
    uint32 restored = 0;
    Array<AutosaveRestoreFailure> failures;
    // 연 항목 중 첫 레벨이다(표 순서 — 없으면 null, STD145).
    AssetId firstLevel{};
    // 고르지 않아 버렸는데 사본을 지우지 못해 남은 항목 수다(Discard 값).
    uint32 undiscarded = 0;
};

} // namespace rocks::editor
