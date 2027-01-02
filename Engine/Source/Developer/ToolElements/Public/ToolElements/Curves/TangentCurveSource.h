#pragma once

#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// TangentCurve 값 하나를 곡선 화면에 보이는 소스다(Docs/Design/UiToolkit 53.12.3절 — UE
// FRichCurveEditorModel). 커브는 빌리고, 이 소스보다 오래 살아야 한다. 밖에서 커브를
// 바꿔도(되돌리기 등) 다음 Revision에서 알아채고 키 핸들을 새로 준다.
//
// 에셋 편집기는 이것을 이어 받아 OnChanged에서 에셋을 고친 것으로 표시한다.
//
// 사용 예:
//   TangentCurveSource source(allocator, curve, Loc("Fx.Size", "Size"), LinearColor::White());
//   (void)view->AddCurve(source);
class ROCKS_TOOLELEMENTS_API TangentCurveSource : public CurveSource {
public:
    TangentCurveSource(Allocator& allocator, TangentCurve& curve, Text name,
                       LinearColor color) noexcept;
    TangentCurveSource(const TangentCurveSource&) = delete;
    TangentCurveSource& operator=(const TangentCurveSource&) = delete;

    void SetReadOnly(bool readOnly) noexcept;

    const Text& Name() const noexcept override;
    LinearColor Color() const noexcept override;
    bool IsReadOnly() const noexcept override;
    uint64 Revision() noexcept override;
    Result<void> ReadKeys(Array<CurveKeyView>& out) noexcept override;
    double Evaluate(double time) const noexcept override;
    Optional<Interval<double>> ValueRange() const noexcept override;
    CurveExtrapolation ExtrapolationBefore() const noexcept override;
    CurveExtrapolation ExtrapolationAfter() const noexcept override;
    Result<CurveKeyHandle> AddKey(double time, double value,
                                  const CurveKeyShape& shape) noexcept override;
    Result<void> AddKeys(Span<const CurveKeyView> keys,
                         Array<CurveKeyHandle>& out) noexcept override;
    Result<void> RemoveKeys(Span<const CurveKeyHandle> keys) noexcept override;
    Result<void> MoveKeys(Span<const CurveKeyMove> moves, EditChange change) noexcept override;
    Result<void> EditKeys(Span<const CurveKeyEdit> edits, EditChange change) noexcept override;
    Result<void> SetExtrapolation(CurveExtrapolation before,
                                  CurveExtrapolation after) noexcept override;

protected:
    // 이 소스로 커브를 바꾼 뒤 불린다.
    virtual void OnChanged(EditChange change) noexcept;

private:
    struct Entry;

    // 밖에서 바뀐 커브에 핸들 표를 맞춘다.
    Result<void> Sync() noexcept;
    // 지금 키의 작업 사본을 만든다(extra칸 더 넣을 자리도 잡는다).
    Result<void> BeginWrite(Array<Entry>& entries, usize extra = 0) noexcept;
    // BeginWrite에 더해 핸들로 찾는 표를 만든다. 읽기 전용이면 Unsupported다.
    Result<void> BeginEdit(Array<Entry>& entries, Array<uint64>& slots) noexcept;
    static Entry* FindEntry(Array<Entry>& entries, Span<const uint64> slots,
                            CurveKeyHandle handle) noexcept;
    // entries로 커브를 바꾸고 자동 접선을 다시 계산한다.
    Result<void> Write(Array<Entry>& entries, EditChange change) noexcept;

    Allocator& allocator_;
    TangentCurve& curve_;
    CurveKeyHandleTable<TangentCurve> handles_;
    Text name_;
    LinearColor color_;
    uint64 revision_ = 1;
    CurveExtrapolation knownBefore_;
    CurveExtrapolation knownAfter_;
    Optional<float> knownDefault_;
    bool readOnly_ = false;
};

} // namespace rocks::ui
