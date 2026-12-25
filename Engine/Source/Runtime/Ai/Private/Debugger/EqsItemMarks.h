#pragma once

#include <Ai/Eqs/EnvQueryRecord.h>
#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

// 디버그 화면에 그리는 item 표시의 색과 글이다(Docs/Design/AiRuntime 15.7.3절, UE
// FEQSSceneProxy::CollectEQSData).
//
// 사용 예:
//   const EqsItemMarks marks(record);
//   char buffer[64];
//   FixedStringBuilder label(buffer);
//   marks.AppendLabel(item, label);
//   out.AddPoint(location, 30.0f, marks.ColorOf(item), label.View());
class EqsItemMarks {
public:
    // record는 이 객체보다 오래 산다.
    explicit EqsItemMarks(const EnvQueryRecord& record) noexcept;

    Color ColorOf(usize item) const noexcept;
    // 시험이 없는 질의의 item처럼 보일 값이 없으면 아무것도 붙이지 않는다.
    void AppendLabel(usize item, StringBuilderBase& out) const noexcept;

private:
    const EnvQueryRecord& record_;
    float lowest_ = 0.0f;
    float highest_ = 0.0f;
};

} // namespace rocks::detail
