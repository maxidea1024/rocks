#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 곡선에 키 하나를 넣고, 필요하면 넣기 전으로 돌린다(Docs/Design/UiToolkit 53.12.4절 가운데 누름).
//
// 사용 예:
//   CurveKeyInsertion insertion(allocator);
//   auto key = insertion.Insert(source, keys, time, value, false);
//   ...
//   (void)insertion.Revert();
class CurveKeyInsertion {
public:
    explicit CurveKeyInsertion(Allocator& allocator) noexcept;

    // 넣은 키가 남아 있는지다. Revert나 Clear 전까지 참이다.
    bool IsActive() const noexcept;

    // keys는 source.ReadKeys의 결과다. 보간은 앞 키(없으면 첫 키, 그것도 없으면 곡선 보간)를
    // 따른다. keepShape면 value 대신 지금 곡선의 값과 기울기로 넣고, 이웃의 자동 접선을 사용자
    // 접선으로 굳혀 곡선 모양을 지킨다(가중 접선 구간은 기울기만 맞는다). 실패하면 아무것도 바뀌지
    // 않는다. 오류는 CurveSource::AddKey와 같다.
    Result<CurveKeyHandle> Insert(CurveSource& source, Span<const CurveKeyView> keys, double time,
                                  double value, bool keepShape) noexcept;
    // 넣은 키를 지우고 이웃의 접선을 처음 값으로 돌린다.
    Result<void> Revert() noexcept;
    // 넣은 것을 확정한다.
    void Clear() noexcept;

private:
    CurveSource* source_ = nullptr;
    CurveKeyHandle key_;
    Array<CurveKeyEdit> undo_;
};

} // namespace rocks::ui
