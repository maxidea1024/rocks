#pragma once

#include "CurveInfoEdits.h"
#include "CurveInfoState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class ComboButton;
class EditableTextBox;
class NumericEntryBox;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonState;

// 커브 Details의 행이다.
enum class CurveInfoField : uint8 {
    Name,
    Bones,
    MaxLod,
};

inline constexpr uint32 CurveInfoFieldCount = 3;

// 고른 커브의 Details 행이다(Docs/Design/MeshEditor 17.11절 MX9g2 7 — UE
// UEditorAnimCurveBoneLinks). 여럿이면 같은 값은 그 값, 다른 값은 "Multiple Values"이고, 고친 값은
// 모두에 쓴다. 연결 본의 수가 서로 다르면 배열을 고칠 수 없다. 칸은 자기가 보이던 커브를 쥔다: 값을
// 치다가 다른 커브를 누르면 고른 것이 먼저 바뀌고 확정이 뒤에 온다. 칸의 콜백은 이 객체를 약하게
// 잡는다. CurveDetailsPanel이 격자보다 오래 갖는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto rows = SharedPtr<CurveInfoRows>::TryMake(allocator, allocator, CurveInfoRows::Args{...});
//   if (rows.Value()->Sync()) { (void)grid->Refresh(); } else { rows.Value()->ShowValues(); }
class CurveInfoRows final : public ui::PropertyGridSource,
                            public EnableSharedFromThis<CurveInfoRows> {
public:
    struct Args {
        SharedPtr<CurveInfoState> state{};
        SharedPtr<CurveInfoEdits> edits{};
        // 연결할 본을 고르는 판이 보이는 스켈레톤이다.
        SharedPtr<SkeletonState> skeleton{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 칸의 값이 바뀌었다. 격자의 행 상태를 맞추는 데 쓴다.
        Delegate<void()> onValuesShown{};
    };

    CurveInfoRows(Allocator& allocator, Args&& args) noexcept;
    ~CurveInfoRows() noexcept override;

    CurveInfoRows(const CurveInfoRows&) = delete;
    CurveInfoRows& operator=(const CurveInfoRows&) = delete;

    // 상태와 편집을 놓는다. 그 뒤 칸의 입력은 아무 일도 하지 않는다.
    void Release() noexcept;

    // 고른 커브나 연결 본이 보이던 것과 다르면 새로 담고 참이다. 그때는 격자를 다시 지어야 한다.
    // 담지 못하면 Warning을 남기고 비운다.
    bool Sync() noexcept;
    // 지금 값을 칸에 보인다.
    void ShowValues() noexcept;

    // 보이는 커브들이다(고른 차례).
    Span<const Name> Curves() const noexcept;

    static uint64 KeyOf(CurveInfoField field) noexcept;
    static uint64 BoneKey(uint32 index) noexcept;

    // 지금 만든 칸이다(없으면 빈 값 — 시험).
    SharedPtr<ui::EditableTextBox> NameBox() const noexcept;
    SharedPtr<ui::NumericEntryBox> MaxLodBox() const noexcept;
    SharedPtr<ui::ComboButton> BoneButton(uint32 index) const noexcept;

    // --- PropertyGridSource ---
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;
    void OnArrayAdd(uint64 key) noexcept override;
    void OnArrayClear(uint64 key) noexcept override;
    void OnArrayInsert(uint64 key) noexcept override;
    void OnArrayDelete(uint64 key) noexcept override;
    void OnArrayDuplicate(uint64 key) noexcept override;
    bool CanArrayInsert(uint64 key) const noexcept override;
    bool CanArrayDuplicate(uint64 key) const noexcept override;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;
    using CurveList = SharedPtr<Array<Name>>;

    // 고른 커브들의 같은 번호의 연결 본이다. 서로 다르면 비어 있다.
    using SharedBone = Optional<Name>;

    // 연결 본 칸 하나다. 칸의 메뉴가 쥔다.
    struct BoneCell {
        CurveList curves;
        uint32 index = 0;
        WeakPtr<ui::ComboButton> button;
    };

    bool CanEdit() const noexcept;
    // 상태의 고른 커브에서 이름과 연결 본을 모은다.
    Result<void> Collect(Array<Name>& curves, Array<SharedBone>& bones,
                         bool& countsDiffer) const noexcept;
    Optional<uint8> SharedMaxLod() const noexcept;
    // 본의 이름이다. 서로 다르면 "Multiple Values"다. 오류: 이름 읽기와 할당의 오류.
    Result<Text> BoneText(const SharedBone& bone) const noexcept;

    ElementResult MakeName(Allocator& allocator) noexcept;
    ElementResult MakeMaxLod(Allocator& allocator) noexcept;
    ElementResult MakeBone(Allocator& allocator, uint32 index) noexcept;
    ElementResult MakeBoneMenu(const SharedPtr<BoneCell>& cell) noexcept;
    void PickBone(const BoneCell& cell, Name bone) noexcept;
    Result<void> ShowName() noexcept;
    Result<void> ShowMaxLod() noexcept;
    void CommitMaxLod(const CurveList& curves, double value) noexcept;

    Allocator& allocator_;
    Args args_;
    // 격자를 다시 지을 때마다 새로 만든다.
    CurveList curves_;
    Array<SharedBone> bones_;
    bool countsDiffer_ = false;
    WeakPtr<ui::EditableTextBox> name_;
    WeakPtr<ui::NumericEntryBox> maxLod_;
    Array<WeakPtr<ui::ComboButton>> boneButtons_;
};

} // namespace rocks::editor
