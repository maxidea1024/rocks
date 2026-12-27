#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendAnalyzer;
class AnimationBlendCells;
class AnimationBlendEdits;
class AnimationBlendSampleCells;

// 블렌드 편집기의 Asset Details에 거는 배치다(Docs/Design/AnimationBlend 10.6.2절 — UE
// FBlendSpaceDetails). 축과 표본의 묶음, 분석 함수, 표본마다의 칸을 놓는다. 표본의 자리에 영향을
// 주는 값은 AnimationBlendEdits로 고치고, 나머지는 필드 행이다. UI 스레드 전용이다.
//
// 사용 예(창이 details를 쥔다):
//   details->Start({.edits = &edits, .analyzer = &analyzer, .cells = &cells, .samples = samples});
//   args.instanceLayouts = details->Layouts();   // AssetDetailsArgs
//   ...
//   if (edits.Revision() != seen) { details->Refresh(); }
class AnimationBlendDetails final : public EnableSharedFromThis<AnimationBlendDetails> {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        AnimationBlendEdits* edits = nullptr;
        AnimationBlendAnalyzer* analyzer = nullptr;
        AnimationBlendCells* cells = nullptr;
        SharedPtr<AnimationBlendSampleCells> samples{};
        // 격자에서 고른 표본과, 격자에서 고르게 하는 함수다.
        Delegate<Optional<uint32>()> selected{};
        Delegate<void(uint32)> select{};
    };

    explicit AnimationBlendDetails(Allocator& allocator) noexcept;
    ~AnimationBlendDetails() noexcept;

    AnimationBlendDetails(const AnimationBlendDetails&) = delete;
    AnimationBlendDetails& operator=(const AnimationBlendDetails&) = delete;

    void Start(StartArgs&& args) noexcept;
    // 그 뒤 남은 행은 아무 일도 하지 않는다. StartArgs의 처리기 안에서 불러도 된다.
    void Release() noexcept;

    // 이 객체의 것이다. 속성 화면이 놓일 때까지 이 객체도 살아야 한다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return Span<const InspectorInstanceLayout>(layouts_, 1);
    }

    // 행의 구성이 바뀌었으면 다시 짓게 한다. 값만 바뀐 것은 AnimationBlendCells가 맞춘다.
    void Refresh() noexcept;

private:
    // 행의 구성을 정하는 값이다.
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept : profiles(allocator) {
        }

        bool operator==(const Shape& other) const noexcept;

        uint32 axes = 0;
        uint32 samples = 0;
        Name axisNames[AnimationBlendMaxAxes]{};
        AnimationBlendAnalysisFunction functions[AnimationBlendMaxAxes]{};
        // 한 장 표본이 하나라도 있는지다.
        bool hasSingleFrame = false;
        bool isAdditive = false;
        Name profile{};
        // 스켈레톤의 블렌드 프로필이다.
        Array<Name> profiles;
    };

    // 축의 값 가운데 초안을 거쳐 쓰는 것이다.
    enum class AxisValue : uint8 {
        Min,
        Max,
        Divisions,
        Snap,
    };

    Result<void> ReadShape(Shape& out) const noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddAxes(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddAnalysis(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSamples(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddInterpolation(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddBoneProfile(InspectorLayoutBuilder& layout) noexcept;

    Result<InspectorCustomRow> MakeAxisRow(uint32 axis, AxisValue value) noexcept;
    Result<SharedPtr<ui::Element>> MakeAxisCell(uint32 axis, AxisValue value,
                                                Allocator& allocator) noexcept;
    Optional<double> ReadAxis(uint32 axis, AxisValue value) const noexcept;
    void WriteAxis(uint32 axis, AxisValue value, double number) noexcept;

    Result<SharedPtr<ui::Element>> MakeFunctionCell(uint32 axis, Allocator& allocator) noexcept;
    void WriteFunction(uint32 axis, uint32 function) noexcept;
    Result<SharedPtr<ui::Element>> MakeAnalysisNotice(Allocator& allocator) noexcept;
    // 왼쪽에 붙은 그림 단추다.
    Result<SharedPtr<ui::Element>> MakeAllSamplesButton(bool removes,
                                                        Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeSampleHeader(uint32 sample, Allocator& allocator) noexcept;
    Text SampleTitle(uint32 sample) const noexcept;
    Result<SharedPtr<ui::Element>> MakeRateCell(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeProfileCell(Allocator& allocator) noexcept;
    void WriteProfile(uint32 choice) noexcept;
    Text NameText(Name name) const noexcept;
    bool CanEdit() const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shape_;
};

} // namespace rocks::editor
