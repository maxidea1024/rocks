#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Interval.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Curves/CurveKeyEdit.h>
#include <ToolElements/Curves/CurveKeyMove.h>
#include <ToolElements/Curves/CurveKeyView.h>

namespace rocks::ui {

// 곡선 화면이 읽고 고치는 곡선 하나다(Docs/Design/UiToolkit 53.12.3절 — UE FCurveModel). 곡선을
// 가진 쪽(에셋·시퀀스 채널)이 구현한다. TangentCurve 값이면 TangentCurveSource를 쓴다.
//
// - 시간과 값은 double이다. 키는 CurveKeyHandle로 가리키고, 핸들은 키를 옮겨도 같다.
// - 쓰기 함수는 전부 되거나 하나도 되지 않는다. 읽기 전용 곡선은 Unsupported다.
// - 되돌리기 기록은 화면의 EditListener가 묶는다. 소스는 값만 바꾼다.
//
// 스레드: UI 스레드 전용이다.
class CurveSource {
public:
    virtual ~CurveSource() = default;

    virtual const Text& Name() const noexcept = 0;
    virtual LinearColor Color() const noexcept = 0;
    virtual bool IsReadOnly() const noexcept = 0;

    // 값이 바뀔 때마다 커진다. 되돌리기처럼 이 interface 밖에서 바뀐 것도 알아채야 한다. 화면이
    // 프레임마다 부른다.
    virtual uint64 Revision() noexcept = 0;
    // 모든 키를 시간 순서로 out에 채운다(out은 비우고 시작한다).
    virtual Result<void> ReadKeys(Array<CurveKeyView>& out) noexcept = 0;
    virtual double Evaluate(double time) const noexcept = 0;
    // 키 범위 안에서 곡선이 내는 값의 범위다. 키가 없으면 비어 있다.
    virtual Optional<Interval<double>> ValueRange() const noexcept = 0;
    // 첫 키 앞과 마지막 키 뒤의 값을 정하는 방식이다.
    virtual CurveExtrapolation ExtrapolationBefore() const noexcept = 0;
    virtual CurveExtrapolation ExtrapolationAfter() const noexcept = 0;

    // 키를 넣고 그 핸들을 돌려준다. 오류: 비유한 값 InvalidArgument, Unsupported, 할당 실패.
    virtual Result<CurveKeyHandle> AddKey(double time, double value,
                                          const CurveKeyShape& shape) noexcept = 0;
    // 키 여럿을 한 번에 넣고 핸들을 같은 순서로 out에 채운다(붙여넣기 등). keys의 핸들은 보지
    // 않는다. 기본 구현은 AddKey를 차례로 부르고, 하나라도 실패하면 넣은 것을 지운다. 키를 통째로
    // 쓸 수 있는 소스는 재정의해 한 번에 쓴다. 오류는 AddKey와 같다.
    ROCKS_TOOLELEMENTS_API virtual Result<void> AddKeys(Span<const CurveKeyView> keys,
                                                        Array<CurveKeyHandle>& out) noexcept;
    // 오류: 없는 핸들 NotFound, Unsupported, 할당 실패.
    virtual Result<void> RemoveKeys(Span<const CurveKeyHandle> keys) noexcept = 0;
    // 키의 시간과 값을 바꾼다. 다른 키와 시간이 같아져도 지우지 않는다. 오류: 비유한 값·겹친 핸들
    // InvalidArgument, NotFound, Unsupported, 할당 실패.
    virtual Result<void> MoveKeys(Span<const CurveKeyMove> moves, EditChange change) noexcept = 0;
    // 키의 모양을 바꾼다. 칸끼리의 규칙은 UE FRichCurveEditorModel::SetKeyAttributes와 같다: 자동
    // 접선 키에 접선을 주면 사용자 접선이 되고, 꺾기가 아니면 두 접선이 같이 바뀐다. 오류는
    // MoveKeys와 같다.
    virtual Result<void> EditKeys(Span<const CurveKeyEdit> edits, EditChange change) noexcept = 0;
    virtual Result<void> SetExtrapolation(CurveExtrapolation before,
                                          CurveExtrapolation after) noexcept = 0;
};

} // namespace rocks::ui
