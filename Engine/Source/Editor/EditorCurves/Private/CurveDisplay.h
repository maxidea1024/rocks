#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 곡선 칸이 지금 보이는 것이다(Docs/Design/RocksStrata 29.8절 ST6d23).
enum class CurveDisplay : uint8 {
    // 아직 읽지 않았다.
    None,
    // 원천 안의 곡선이다.
    Internal,
    // 외부 곡선 에셋이다.
    External,
    // 참조가 풀리지 않는다.
    MissingAsset,
    // 대상이 둘 이상이다.
    Multiple,
};

// 곡선을 그리는 상태인지다. 아니면 글을 보인다.
constexpr bool ShowsCurves(CurveDisplay display) noexcept {
    return display == CurveDisplay::Internal || display == CurveDisplay::External;
}

} // namespace rocks::editor
