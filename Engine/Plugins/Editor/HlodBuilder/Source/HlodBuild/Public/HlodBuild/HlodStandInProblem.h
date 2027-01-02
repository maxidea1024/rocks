#pragma once

#include <Base/Types.h>

namespace rocks {

// 대신 하나를 굽지 못한 까닭이다(Docs/Design/Hlod 3.8절).
enum class HlodStandInProblem : uint8 {
    None,
    // 층 에셋을 열 수 없다.
    LayerUnreadable,
    // 층이나 Component가 고른 빌더가 등록되지 않았다(HlodBuilderMissing).
    BuilderMissing,
    // 메시를 열거나 빌드할 수 없다(HlodSourceMissing).
    SourceMissing,
    // 굽는 동안 메시의 파일이 바뀌었다(HlodSourceChanged).
    SourceChanged,
    // 빌더가 실패했다.
    BuildFailed
};

} // namespace rocks
