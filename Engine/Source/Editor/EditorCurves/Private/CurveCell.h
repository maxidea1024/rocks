#pragma once

#include "CurveCellPart.h"
#include "CurveCellSource.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Inspector/FieldHandle.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Editing/EditListener.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks {

class CurveAsset;

} // namespace rocks

namespace rocks::ui {

class CurveView;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct InspectorValueArgs;

// Inspector 행 안의 곡선 화면이다(Docs/Design/RocksStrata 29.8절 ST6d18 — UE
// FCurveStructCustomization의 값 칸). 커브 원천 하나의 곡선들을 그리고 고친다.
//
// 곡선마다 작업 사본을 쥔다. 고치는 동안에는 작업 사본이 앞서고, 바뀔 때마다 대상에 쓴다. 끌기
// 한 번은 되돌리기 하나다. 외부 곡선(asset)이 있으면 그 에셋의 곡선을 흐린 색으로 보이기만 하고,
// 에셋이 바뀌면 다음 프레임에 따라간다. 대상이 둘 이상이면 곡선 대신 글을 보인다.
//
// 수명: 셰이퍼와 Inspector 원본보다 먼저 부순다. 끄는 중에 부수면 그 끌기를 취소한다. 화면이 이
// 객체를 가리키므로 옮기지 않는다. UI 스레드 전용이다.
//
// 사용 예(값 칸 공장):
//   auto cell = SharedPtr<CurveCell>::TryMake(allocator, allocator, args.ui.shaper,
//                                             CurveCellParts(args.handle.Type().type));
//   if (auto made = cell.Value()->Initialize(args.ui.fontSize); !made) { ... }
//   if (auto shown = cell.Value()->Show(args); !shown) { ... }
class CurveCell final : public ui::Frame, private ui::EditListener {
    ROCKS_UI_ELEMENT(CurveCell, ui::Frame)

public:
    CurveCell(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
              Span<const CurveCellPart> parts) noexcept;
    ~CurveCell() noexcept override;

    // 화면과 글을 만든다. 오류: 곡선이 없는 형식 InvalidArgument, 두 번 AlreadyExists, 요소
    // 만들기의 오류.
    Result<void> Initialize(float fontSize) noexcept;

    // 행의 지금 값을 보인다. 값이 그대로면 화면(고른 키, 보는 범위)을 건드리지 않는다. 오류: 행
    // 읽기의 오류, 할당 실패(앞 값이 남는다).
    Result<void> Show(const InspectorValueArgs& args) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::CurveView>& View() const noexcept {
        return view_;
    }

    // 곡선 대신 보이는 글이다. 숨어 있으면 곡선을 보이는 중이다.
    const SharedPtr<ui::TextLabel>& Notice() const noexcept {
        return notice_;
    }

    // part번 곡선의 화면 번호와 소스다. part는 곡선 수보다 작아야 한다.
    ui::CurveId CurveAt(usize part) const noexcept;
    CurveCellSource& SourceAt(usize part) const noexcept;

private:
    // 칸이 지금 보이는 것이다.
    enum class Display : uint8 {
        // 원천 안의 곡선이다.
        Internal,
        // 외부 곡선 에셋이다.
        External,
        // 참조가 풀리지 않는다.
        MissingAsset,
        // 대상이 둘 이상이다.
        Multiple,
    };

    struct Curve {
        UniquePtr<CurveCellSource> source;
        ui::CurveId id = ui::CurveId::None;
    };

    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

    // 대상의 값을 작업 사본에 옮긴다.
    Result<void> Reload() noexcept;
    Result<void> ApplyDisplay(Display display, ObjectHandle asset) noexcept;
    // 처음 보이는 범위로 둔다. 키가 있으면 키에 맞춘다.
    void ResetRange() noexcept;
    // part번 작업 사본을 stored로 맞춘다. 같으면 두어서 고른 키가 남는다.
    Result<void> Follow(usize part, const TangentCurve& stored) noexcept;
    // 외부 에셋이다. 풀리지 않으면 null이다.
    const CurveAsset* ReadAsset(ObjectHandle asset) const noexcept;
    Result<void> FollowAsset(const CurveAsset& asset) noexcept;
    void PollAsset() noexcept;
    // part번 작업 사본을 대상에 쓴다. 열린 편집이 없으면 쓰지 않는다.
    void Write(usize part) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Span<const CurveCellPart> parts_;
    FieldHandle handle_;
    float fontSize_ = 0;
    SharedPtr<ui::Element> box_;
    SharedPtr<ui::CurveView> view_;
    SharedPtr<ui::TextLabel> notice_;
    Array<Curve> curves_;
    // 아직 보인 적이 없으면 비어 있다.
    Optional<Display> display_;
    ObjectHandle asset_{};
    bool locked_ = false;
    // 되돌리기 묶음이 열려 있다.
    bool editing_ = false;
    // 이 묶음의 쓰기가 실패했다. 묶음을 닫을 때 취소한다.
    bool writeFailed_ = false;
    // 부서지는 중이다. 값을 다시 읽지 않는다.
    bool closing_ = false;
};

} // namespace rocks::editor
