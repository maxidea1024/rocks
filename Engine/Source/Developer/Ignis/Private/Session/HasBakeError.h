#pragma once

#include <Core/Containers/Span.h>
#include <Ignis/BakeDiagnostic.h>

namespace rocks::bake_session {

// 굽지 못하게 하는 진단(Error)이 있는지다.
inline bool HasBakeError(Span<const BakeDiagnostic> diagnostics) noexcept {
    for (const BakeDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::bake_session
