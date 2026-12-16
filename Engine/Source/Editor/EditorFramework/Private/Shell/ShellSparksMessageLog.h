#pragma once

#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

class SparksDiagnosticList;

// Message Log의 Sparks listing id다(알림 링크·finder가 쓴다).
inline constexpr StringView SparksMessageLogId = "Sparks";

// Sparks 저장 compile 진단을 보이는 Message Log listing이다(Docs/Design/ScriptRuntime/
// 37-EI6f4d.ko.md 32.126절 d3-D4). 진단 하나가 Error 메시지 하나다. Copy 글은 Output Log 줄과 같은
// AppendSparksDiagnosticText다. 상태 글은 compile 중이면 `Compiling Sparks scripts...`, 빠진 진단이
// 있으면 그 안내다.
//
// 사용 예(셸):
//   ShellSparksMessageLog listing(sparksSave.Diagnostics());
//   (void)messageLogs.Register(SparksMessageLogId, ShellSparksMessageLog::DisplayName(), listing);
//
// 수명: diagnostics보다 먼저 부서지고, 등록부에서 먼저 뺀다. UI 스레드 전용이다.
class ShellSparksMessageLog final : public MessageLogListing {
public:
    explicit ShellSparksMessageLog(const SparksDiagnosticList& diagnostics) noexcept
        : diagnostics_(diagnostics) {
    }

    // 범주 목록의 표시 이름이다(`Sparks`).
    static Text DisplayName() noexcept;

    uint64 Version() const noexcept override;
    usize Count() const noexcept override;
    MessageLogMessageView At(usize index) const noexcept override;
    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
    Text StatusText() const noexcept override;

private:
    const SparksDiagnosticList& diagnostics_;
};

} // namespace rocks::editor
