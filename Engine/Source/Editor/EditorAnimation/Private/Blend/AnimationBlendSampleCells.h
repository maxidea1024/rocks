#pragma once

#include "AnimationBlendSampleRow.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks {

struct AnimationBlendSample;

} // namespace rocks

namespace rocks::editor {

class AnimationBlendAnalyzer;
class AnimationBlendCells;
class AnimationBlendEdits;

// 표본 하나의 값을 고치는 칸들이다(Docs/Design/AnimationBlend 10.6.2절 — UE FBlendSampleDetails).
// 속성 화면의 "Blend Samples" 묶음과 격자의 오른쪽 메뉴가 함께 쓴다. 칸은 표본을 번호로 가리킨다.
// 그 번호의 표본이 없어지면 칸은 비고 꺼진다. UI 스레드 전용이다.
//
// 사용 예:
//   for (uint32 index = 0; index < AnimationBlendSampleRowCount; ++index) {
//       const auto row = static_cast<AnimationBlendSampleRow>(index);
//       if (rows.HasRow(row)) {
//           auto cell = rows.MakeValue(row, sample, allocator, ui);   // 이름은 rows.RowName(row)
//       }
//   }
class AnimationBlendSampleCells final : public EnableSharedFromThis<AnimationBlendSampleCells> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    // 포인터는 Release까지 산다.
    struct StartArgs {
        AnimationBlendEdits* edits = nullptr;
        AnimationBlendAnalyzer* analyzer = nullptr;
        AnimationBlendCells* cells = nullptr;
        // 숫자 칸으로 옮기지 못한 까닭이다(없어도 된다). 다른 실패는 edits가 알린다.
        Delegate<void(ErrorCode)> onRefused{};
        // Duplicate가 만든 표본의 번호다(없어도 된다).
        Delegate<void(uint32)> onAdded{};
    };

    explicit AnimationBlendSampleCells(Allocator& allocator) noexcept;
    ~AnimationBlendSampleCells() noexcept;

    AnimationBlendSampleCells(const AnimationBlendSampleCells&) = delete;
    AnimationBlendSampleCells& operator=(const AnimationBlendSampleCells&) = delete;

    void Start(StartArgs&& args) noexcept;
    // 그 뒤 남은 칸은 아무 일도 하지 않는다. StartArgs의 처리기 안에서 불러도 된다.
    void Release() noexcept;

    // 지금의 축과 분석으로 이 행이 있는지다.
    bool HasRow(AnimationBlendSampleRow row) const noexcept;
    Text RowName(AnimationBlendSampleRow row) const noexcept;
    // 없으면 빈 Text다.
    Text RowToolTip(AnimationBlendSampleRow row) const noexcept;
    // 행의 이름 칸을 대신하는 단추가 있는 행인지다(Move, Duplicate).
    static bool HasNameButton(AnimationBlendSampleRow row) noexcept;

    // 이름 칸의 단추다. onRun은 단추가 표본을 옮기거나 복사한 뒤에 불린다. 메뉴가 닫을 때 쓴다.
    // 오류: 단추가 없는 행 InvalidArgument, Release 뒤 NotReady, 만들기의 오류.
    ElementResult MakeName(AnimationBlendSampleRow row, uint32 sample, Allocator& allocator,
                           const InspectorRowUi& ui, Delegate<void()>&& onRun = {}) noexcept;
    // 값 칸이다. onRun은 MakeName과 같다. 오류: Release 뒤 NotReady, 만들기의 오류.
    ElementResult MakeValue(AnimationBlendSampleRow row, uint32 sample, Allocator& allocator,
                            const InspectorRowUi& ui, Delegate<void()>&& onRun = {}) noexcept;
    // 모든 행을 이름과 칸의 두 줄로 쌓은 판이다. 오른쪽 메뉴에 넣는다. close는 표본을 옮기거나
    // 복사한 뒤에 불린다. 오류: Release 뒤 NotReady, 만들기의 오류.
    ElementResult MakePanel(uint32 sample, Allocator& allocator, const InspectorRowUi& ui,
                            Delegate<void()>&& close) noexcept;

private:
    ElementResult MakeAxisValue(uint32 axis, uint32 sample, Allocator& allocator,
                                const InspectorRowUi& ui) noexcept;
    ElementResult MakeAnimation(uint32 sample, Allocator& allocator,
                                const InspectorRowUi& ui) noexcept;
    ElementResult MakeRateScale(uint32 sample, Allocator& allocator,
                                const InspectorRowUi& ui) noexcept;
    ElementResult MakeSingleFrame(uint32 sample, Allocator& allocator,
                                  const InspectorRowUi& ui) noexcept;
    ElementResult MakeIncludeInAnalyzeAll(uint32 sample, Allocator& allocator,
                                          const InspectorRowUi& ui) noexcept;
    // 축마다 하나씩, 폭을 고르게 나눈다.
    ElementResult MakeMeasured(AnimationBlendSampleRow row, uint32 sample, Allocator& allocator,
                               const InspectorRowUi& ui, Delegate<void()>&& onRun) noexcept;
    const AnimationBlendSample* Find(uint32 sample) const noexcept;
    Text MeasuredText(uint32 sample, uint32 axis) const noexcept;
    // 표본의 값 하나를 바꾼다. change는 표본의 사본을 고친다.
    void SetSample(StringView title, uint32 sample,
                   const Delegate<void(AnimationBlendSample&)>& change) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
};

} // namespace rocks::editor
