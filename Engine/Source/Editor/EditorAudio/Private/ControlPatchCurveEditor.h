#pragma once

#include "ControlPatchCaption.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Editing/EditListener.h>

namespace rocks {

class ControlPatch;
class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class CurveSource;
class CurveView;
class Element;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
struct CommandResult;
struct ControlPatchInputState;

// 고칠 patch와 그 문서다. 문서나 명령이 없으면 보기만 한다.
struct ControlPatchEditTarget {
    ObjectHandle patch{};
    EditorPackageSet* packages = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
};

// patch 입력 하나의 Custom 곡선을 그리고 고치는 칸이다(Docs/Design/AudioSystem 3.66절). 제목과
// 고른 키의 숫자 칸 아래에 곡선 화면이 있다.
//
// 곡선의 작업 사본을 쥐고, 바뀔 때마다 patch의 inputs에 명령으로 쓴다. 끌기 한 번은 되돌리기
// 하나다. 묶음이 닫혀 있으면 셸 프레임마다 에셋 값을 다시 따르므로, 되돌리기와 거절된 쓰기도 다음
// 프레임에 맞는다. 외부 곡선과 읽기 전용 문서는 키만 보인다.
//
// 수명: target이 가리키는 것보다 먼저 부순다. 끄는 중에 부수면 그 끌기를 취소한다. 화면이 이
// 객체를 가리키므로 옮기지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   ControlPatchCurveEditor curve(allocator, target, 0);
//   (void)curve.Initialize(shaper);
//   curve.Show(state);        // 셸 프레임마다
class ControlPatchCurveEditor final : private ui::EditListener {
public:
    ControlPatchCurveEditor(Allocator& allocator, const ControlPatchEditTarget& target,
                            usize input) noexcept;
    ~ControlPatchCurveEditor() noexcept;

    ControlPatchCurveEditor(const ControlPatchCurveEditor&) = delete;
    ControlPatchCurveEditor& operator=(const ControlPatchCurveEditor&) = delete;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 입력의 지금 값을 보인다. state의 종류는 Custom이고 까닭이 없다(FindControlPatchProblem).
    void Show(const ControlPatchInputState& state) noexcept;

    // 아래 셋은 Initialize 뒤에만 null이 아니다.
    SharedPtr<ui::Element> Content() const noexcept;
    const SharedPtr<ui::CurveView>& View() const noexcept {
        return view_;
    }

    ui::CurveSource* Source() const noexcept;
    ui::CurveId Curve() const noexcept {
        return curveId_;
    }

    // 곡선이 화면에 그려졌는지다.
    bool IsDrawn() const noexcept;

private:
    class PatchCurveSource;

    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

    // 작업 사본을 에셋에 쓴다. 열린 묶음이 없으면 쓰지 않는다(다음 Show가 에셋 값으로 돌린다).
    void WriteCurve() noexcept;
    // 이 번호의 입력이 아직 여기서 고치는 곡선인지다(다른 길로 바뀌었을 수 있다).
    bool OwnsInput(const ControlPatch& patch) const noexcept;
    Result<bool> WriteInput(ObjectHandle object) noexcept;
    Result<void> Update(const ControlPatchInputState& state) noexcept;
    Result<void> UpdateRange(const ControlPatchInputState& state) noexcept;
    Result<Text> HoverText(double time, double value) const noexcept;
    void NoteRejected(StringView action, const CommandResult& result) noexcept;

    Allocator& allocator_;
    ControlPatchEditTarget target_;
    usize input_ = 0;
    SharedPtr<ui::TextShaper> shaper_;
    TangentCurve curve_;
    UniquePtr<PatchCurveSource> source_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::CurveView> view_;
    ui::CurveId curveId_ = ui::CurveId::None;
    ControlPatchCaption caption_;
    // 열린 묶음의 번호다. 0이면 닫혀 있다.
    uint64 transaction_ = 0;
    // 이 묶음의 거절을 이미 적었다.
    bool rejectionNoted_ = false;
    // 마지막 쓰기가 거절됐다. 묶음을 닫을 때 반쯤 쓴 값을 남기지 않고 취소한다.
    bool writeFailed_ = false;
    bool failureNoted_ = false;
    // 처음 범위를 맞춘 적이 있고, 그때 출력이 값을 잘랐는지다.
    bool ranged_ = false;
    bool clamps_ = true;
};

} // namespace rocks::editor
