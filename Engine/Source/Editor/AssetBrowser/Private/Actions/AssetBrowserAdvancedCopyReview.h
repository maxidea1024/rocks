#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {
class AssetIndex;
} // namespace rocks

namespace rocks::editor {

class AssetAdvancedCopyPlan;

// Advanced Copy 보고 대화상자에 넘기는 것이다(Docs/Design/RocksStrata 36장 36.3절 23). plan은
// 동작이 쥔 계획이고(대화상자가 고름을 바꾼다), Generate Dependencies를 바꾸면
// index·paths·targetFolder로 plan을 다시 만든다(AssetAdvancedCopyPlan::Build).
//
// 수명: 모두 답 콜백을 부를 때까지 산다(동작이 쥔다). UI 스레드 전용이다.
struct AssetBrowserAdvancedCopyReview {
    AssetAdvancedCopyPlan* plan = nullptr;
    const AssetIndex* index = nullptr;
    Span<const StringView> paths{};
    StringView targetFolder{};
};

} // namespace rocks::editor
