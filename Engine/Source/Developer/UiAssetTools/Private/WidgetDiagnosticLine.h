#pragma once

#include <Core/Text/StringBuilder.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>

// validate --ui와 쿠킹 처리기가 같이 쓰는 진단 줄이다(Docs/Design/UiToolkit/51-Ut5Completion/
// 51.09-Ug5Design.ko.md): `<명령>: RUI<코드>: <경로>: <이름>[: slot ..][: widget ..][: field ..]`,
// 코드가 없으면 `<명령>: <ErrorCode>: <경로>: the widget asset does not compile`. 줄 끝 개행은 쓰지
// 않는다.
namespace rocks::ui_asset_tools {

template <usize Capacity>
Result<void> AppendWidgetDiagnostic(StringBuilder<Capacity>& line, StringView command,
                                    StringView path, ErrorCode error,
                                    const ui::WidgetCompileDiagnostic& diagnostic) noexcept {
    if (diagnostic.code == ui::WidgetCompileDiagnosticCode::None) {
        return line.TryAppendFormat("{}: {}: {}: the widget asset does not compile", command,
                                    ErrorCodeName(error), path);
    }

    auto appended =
        line.TryAppendFormat("{}: RUI{}: {}: {}", command, static_cast<uint32>(diagnostic.code),
                             path, ui::WidgetCompileDiagnosticName(diagnostic.code));
    if (appended && !diagnostic.slot.IsEmpty()) {
        appended = line.TryAppendFormat(": slot {}", diagnostic.slot.View());
    }

    if (appended && diagnostic.widget != Guid{}) {
        appended = line.TryAppendFormat(": widget {}", diagnostic.widget);
    }

    if (appended && diagnostic.field != Guid{}) {
        appended = line.TryAppendFormat(": field {}", diagnostic.field);
    }

    return appended;
}

} // namespace rocks::ui_asset_tools
