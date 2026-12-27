#pragma once

#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace procedural_mesh_test_support {

// ProceduralMesh 모듈의 Warning 가운데 text가 든 것의 수를 센다. text는 이 객체보다 오래 산다.
class WarningCounter final : public rocks::RuntimeLogSink {
public:
    explicit WarningCounter(rocks::StringView text) noexcept : text_(text) {
    }

    rocks::Result<void> Write(const rocks::LogEvent& event) noexcept override {
        if (event.level == rocks::LogLevel::Warning && event.category == "ProceduralMesh" &&
            rocks::StringView(event.message)
                .Contains(text_, rocks::StringComparison::CaseSensitive)) {
            ++count;
        }

        return rocks::Result<void>::Success();
    }

    rocks::uint32 count = 0;

private:
    rocks::StringView text_;
};

} // namespace procedural_mesh_test_support
