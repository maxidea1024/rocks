#pragma once

#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileOutcome.h>

namespace rocks {

// 지형 파일을 읽은 결과와 화면에 보일 까닭이다(Docs/Design/Terrain 7.9.5절).
//
// 사용 예:
//   const TerrainFileReport report = format.ReadHeights(files, path, size, heights);
//   if (report.IsError()) { panel.ShowError(report.message); }
struct TerrainFileReport {
    TerrainFileOutcome outcome = TerrainFileOutcome::Success;
    // Error일 때의 코드다. 그 밖에는 None이다.
    ErrorCode error = ErrorCode::None;
    // Warning과 Error의 까닭이다. Success면 비어 있다.
    Text message;

    static TerrainFileReport Warning(Text message) noexcept {
        return {.outcome = TerrainFileOutcome::Warning, .message = Move(message)};
    }

    static TerrainFileReport Error(ErrorCode error, Text message) noexcept {
        return {.outcome = TerrainFileOutcome::Error, .error = error, .message = Move(message)};
    }

    bool IsError() const noexcept {
        return outcome == TerrainFileOutcome::Error;
    }

    // 더 나쁜 쪽을 남긴다. 같으면 먼저 온 것이다.
    void Merge(TerrainFileReport&& other) noexcept {
        if (other.outcome > outcome) {
            *this = Move(other);
        }
    }
};

} // namespace rocks
