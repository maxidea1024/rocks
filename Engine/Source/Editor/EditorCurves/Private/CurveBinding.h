#pragma once

#include "CurveCellPart.h"
#include "CurveCellSource.h"
#include "CurveDisplay.h"
#include "CurvePaneState.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Inspector/FieldHandle.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class CurveAsset;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

struct InspectorValueArgs;

// 커브 원천 행 하나의 작업 사본과 쓰기 길이다(Docs/Design/RocksStrata 29.8절 ST6d23 STD419). 칸의
// 화면과 떨어진 창의 화면이 이것 하나를 함께 본다.
//
// 고치는 동안에는 작업 사본이 앞서고, 바뀔 때마다 대상에 쓴다. BeginEdit부터 EndEdit까지가
// 되돌리기 하나다. 외부 곡선이 있으면 그 에셋을 따라가고 고치지 않는다.
//
// 수명: 화면과 행의 짝(CurveRow)이 SharedPtr로 쥔다. 행이 사라지면 Detach로 끊는다. 그 뒤에는
// 읽지도 쓰지도 않는다. 화면은 곡선(SourceAt)을 뗀 뒤에 놓는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto binding = SharedPtr<CurveBinding>::TryMake(allocator, allocator, parts);
//   if (auto made = binding.Value()->Initialize(); !made) { ... }
//   if (auto shown = binding.Value()->Show(args); !shown) { ... }
class CurveBinding final {
public:
    using ChangedHandler = Delegate<void()>;

    CurveBinding(Allocator& allocator, Span<const CurveCellPart> parts) noexcept;

    CurveBinding(const CurveBinding&) = delete;
    CurveBinding& operator=(const CurveBinding&) = delete;

    // 작업 사본을 만든다. 오류: 곡선이 없는 형식 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;

    // 행의 지금 값을 읽는다. 값이 그대로면 곡선을 건드리지 않는다. 오류: 행 읽기의 오류, 할당
    // 실패(앞 값이 남는다).
    Result<void> Show(const InspectorValueArgs& args) noexcept;
    // 행이 사라졌다. 그 행의 편집은 원본이 이미 취소했다.
    void Detach() noexcept;

    CurveDisplay Display() const noexcept {
        return display_;
    }

    // 외부 곡선의 에셋이다. 다른 상태면 빈 handle이다.
    ObjectHandle Asset() const noexcept {
        return asset_;
    }

    // 색 원천이다. 그라데이션이 있다.
    bool IsColor() const noexcept;
    bool IsEditing() const noexcept {
        return editing_;
    }

    // 행의 표시 이름이다.
    const Text& PropertyName() const noexcept {
        return propertyName_;
    }

    const FieldHandle& Handle() const noexcept {
        return handle_;
    }

    usize Count() const noexcept {
        return sources_.Size();
    }

    // part는 Count보다 작아야 한다.
    CurveCellSource& SourceAt(usize part) const noexcept {
        return *sources_[part];
    }

    // 편집 하나를 연다. 다른 화면이 이미 열었으면 거짓이고, 그 뒤의 쓰기는 열려 있는 편집에 든다.
    bool BeginEdit(StringView title) noexcept;
    // BeginEdit가 참이었던 화면이 닫는다. 쓰기가 하나라도 실패했으면 취소한다. 그다음 값을 다시
    // 읽는다(Reload).
    void EndEdit(bool applied) noexcept;
    // 대상의 값을 작업 사본에 옮긴다. 고치는 동안에는 하는 일이 없다. 오류는 Warning으로 남긴다.
    void Reload() noexcept;

    // 외부 곡선의 에셋이 바뀌었거나 사라졌거나 돌아왔으면 따라간다. 칸이 프레임마다 부른다.
    void PollAsset() noexcept;

    // 보이는 것(Display, Asset, 흐림, 읽기 전용)이나 작업 사본이 바뀔 때 부른다. 처리기는 읽기만
    // 한다. 오류는 MulticastDelegate::TryAdd와 같다.
    Result<DelegateHandle> AddOnChanged(ChangedHandler&& handler) noexcept;
    void RemoveOnChanged(DelegateHandle handle) noexcept;

    // 칸 화면과 창 화면의 보기 상태다. 격자가 칸을 버려도 여기에 남는다.
    CurvePaneState cellState;
    CurvePaneState windowState;
    // 칸 화면을 두 번 눌렀다. 누른 화면과 그 자리(창의 UI 좌표)를 받는다. 행의 짝이 묶고 Detach가
    // 푼다.
    Delegate<void(const ui::Element& pane, Vec2 at)> onOpen;

private:
    Result<void> Read() noexcept;
    // Read가 무엇이든 바꿨으면 알린다.
    Result<void> ReadAndTell() noexcept;
    void SetDisplay(CurveDisplay display, ObjectHandle asset) noexcept;
    // part번 작업 사본을 stored로 맞춘다. 같으면 두어서 고른 키가 남는다.
    Result<void> Follow(usize part, const TangentCurve& stored) noexcept;
    Result<void> FollowInside() noexcept;
    Result<void> FollowAsset(const CurveAsset& asset) noexcept;
    // part번 작업 사본을 대상에 쓴다. 열린 편집이 없으면 쓰지 않는다.
    void Write(usize part) noexcept;

    Allocator& allocator_;
    Span<const CurveCellPart> parts_;
    Array<UniquePtr<CurveCellSource>> sources_;
    FieldHandle handle_;
    Text propertyName_;
    MulticastDelegate<void()> changed_;
    CurveDisplay display_ = CurveDisplay::None;
    ObjectHandle asset_{};
    bool locked_ = false;
    bool editing_ = false;
    // 이 편집의 쓰기가 실패했다. 닫을 때 취소한다.
    bool writeFailed_ = false;
    // 이번 읽기가 작업 사본이나 보이는 것을 바꿨다.
    bool dirty_ = false;
};

} // namespace rocks::editor
