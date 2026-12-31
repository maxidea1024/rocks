#pragma once

#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 바뀌지 않는 TangentCurve 값 하나를 읽기만 하는 소스다(Docs/Design/UiToolkit 53.12.3절). 표본을
// 만들거나 작은 그림을 그릴 때처럼 const 값만 있을 때 쓴다. 고칠 수 있는 값이면
// TangentCurveSource다.
//
// 커브는 빌린다. 이 소스보다 오래 살고 그동안 바뀌지 않아야 한다. 값이 새것으로 바뀌면 소스를 새로
// 만든다. 키 핸들은 자리로 정한다. 쓰기는 모두 Unsupported다.
//
// 사용 예:
//   FixedCurveSource source(clipCurve->curve, Text::FromValue(name), color);
//   (void)source.ReadKeys(keys);
//   (void)SampleCurve(source, keys.View(), space, points);
class ROCKS_TOOLELEMENTS_API FixedCurveSource final : public CurveSource {
public:
    FixedCurveSource(const TangentCurve& curve, Text name, LinearColor color) noexcept;
    FixedCurveSource(const FixedCurveSource&) = delete;
    FixedCurveSource& operator=(const FixedCurveSource&) = delete;

    const Text& Name() const noexcept override;
    LinearColor Color() const noexcept override;
    bool IsReadOnly() const noexcept override;
    // 늘 같다.
    uint64 Revision() noexcept override;
    Result<void> ReadKeys(Array<CurveKeyView>& out) noexcept override;
    double Evaluate(double time) const noexcept override;
    Optional<Interval<double>> ValueRange() const noexcept override;
    CurveExtrapolation ExtrapolationBefore() const noexcept override;
    CurveExtrapolation ExtrapolationAfter() const noexcept override;
    Result<CurveKeyHandle> AddKey(double time, double value,
                                  const CurveKeyShape& shape) noexcept override;
    Result<void> RemoveKeys(Span<const CurveKeyHandle> keys) noexcept override;
    Result<void> MoveKeys(Span<const CurveKeyMove> moves, EditChange change) noexcept override;
    Result<void> EditKeys(Span<const CurveKeyEdit> edits, EditChange change) noexcept override;
    Result<void> SetExtrapolation(CurveExtrapolation before,
                                  CurveExtrapolation after) noexcept override;

private:
    const TangentCurve& curve_;
    Text name_;
    LinearColor color_;
};

} // namespace rocks::ui
