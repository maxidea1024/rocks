#pragma once

#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../GraphView/Tests/GraphViewTestIconProbe.h"
#include "../Private/Blend/AnimationBlendGrid.h"
#include "../Private/Blend/AnimationBlendGridSource.h"
#include "../Private/Blend/AnimationBlendGridView.h"

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

#include <Base/InitializerList.h>

// 블렌드 격자 화면 시험이 함께 쓰는 소스와 화면이다.

namespace rocks::editor::animation_blend_grid_test_support {

inline bool Near(double value, double expected, double tolerance = 1.0e-3) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// 배열로 만든 블렌드다. 편집 묶음의 계약(겹치지 않는 묶음, 묶음 안에서만 옮기기)을 확인한다.
class FakeBlend final : public AnimationBlendGridSource {
public:
    explicit FakeBlend(Allocator& allocator) noexcept
        : axes(allocator), samples(allocator), before(allocator) {
    }

    // 0–600을 여섯 칸, −180–180을 네 칸으로 나눈 두 축이다.
    bool TwoAxes() noexcept {
        AnimationBlendAxis speed;
        speed.min = 0;
        speed.max = 600;
        speed.gridDivisions = 6;
        AnimationBlendAxis direction;
        direction.min = -180;
        direction.max = 180;
        direction.gridDivisions = 4;
        return axes.TryPushBack(speed) && axes.TryPushBack(direction);
    }

    bool Add(Vec2 position) noexcept {
        AnimationBlendSample sample;
        sample.clip = static_cast<uint32>(samples.Size());
        sample.position = position;
        ++revision;
        return static_cast<bool>(samples.TryPushBack(sample));
    }

    // 모서리 넷과 가운데다.
    bool FiveSamples() noexcept {
        return Add({0, -180}) && Add({600, -180}) && Add({0, 180}) && Add({600, 180}) &&
               Add({300, 0});
    }

    uint64 Revision() noexcept override {
        return revision;
    }

    Span<const AnimationBlendAxis> Axes() const noexcept override {
        return axes.View();
    }

    Span<const AnimationBlendSample> Samples() const noexcept override {
        return samples.View();
    }

    bool UsesGrid() const noexcept override {
        return usesGrid;
    }

    AnimationBlendDiagonal Diagonal() const noexcept override {
        return AnimationBlendDiagonal::Tangential;
    }

    bool HasPlacementIssue() const noexcept override {
        return hasIssue || samples.IsEmpty();
    }

    Text AxisName(uint32 axis) const noexcept override {
        return axis == 0 && !axes.IsEmpty() ? Text::FromValue("Speed") : Text();
    }

    AssetId SampleClip(uint32 sample) const noexcept override {
        AssetId clip;
        clip.value = sample < samples.Size() ? Guid{1, samples[sample].clip} : Guid{};
        return clip;
    }

    Text SampleName(uint32 sample) const noexcept override {
        return sample < samples.Size() && sample != unnamed ? Text::FromValue("Walk") : Text();
    }

    Text SampleIssue(uint32 sample) const noexcept override {
        return sample == broken ? Text::FromValue("Broken") : Text();
    }

    Optional<int32> SampleFrame(uint32 sample) const noexcept override {
        return sample == framed ? Optional<int32>(3) : Optional<int32>();
    }

    bool BeginEdit(const Text& label) noexcept override {
        CHECK(!label.IsEmpty());
        if (open) {
            return false;
        }

        open = true;
        ++begun;
        before.Clear();
        CHECK(before.TryAppend(samples.View()));
        return true;
    }

    Result<void> MoveSample(const AnimationBlendSampleMove& move) noexcept override {
        CHECK(open);
        ++moves;
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        if (move.sample >= samples.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Vec2 next = before[move.sample].position;
        next.x = move.movesX ? move.position.x : next.x;
        next.y = move.movesY ? move.position.y : next.y;
        for (usize i = 0; i < samples.Size(); ++i) {
            if (i != move.sample &&
                IsSameAnimationBlendPosition(axes.View(), samples[i].position, next)) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        samples[move.sample].position = next;
        ++revision;
        return Result<void>::Success();
    }

    void EndEdit(bool apply) noexcept override {
        CHECK(open);
        open = false;
        ++(apply ? kept : dropped);
        if (!apply) {
            samples.Clear();
            CHECK(samples.TryAppend(before.View()));
            ++revision;
        }
    }

    Vec2 At(usize sample) const noexcept {
        return samples[sample].position;
    }

    static constexpr uint32 NoSample = AnimationBlendNoIndex;

    Array<AnimationBlendAxis> axes;
    Array<AnimationBlendSample> samples;
    Array<AnimationBlendSample> before;
    uint64 revision = 1;
    bool usesGrid = false;
    bool hasIssue = false;
    uint32 unnamed = NoSample;
    uint32 broken = NoSample;
    uint32 framed = NoSample;
    // 다음 옮기기가 돌려줄 오류다.
    ErrorCode failure = ErrorCode::None;
    bool open = false;
    int32 begun = 0;
    int32 moves = 0;
    int32 kept = 0;
    int32 dropped = 0;
};

// 입력을 보내는 화면이다. 요소 좌표가 창 좌표다.
struct GridBenchBase {
    static constexpr Vec2 Size{400, 300};

    SystemAllocator allocator;
    FakeBlend blend{allocator};
    ui::Application app{allocator};
    // 창의 배율이다. 배율이 1이 아니면 창 좌표는 요소 좌표에 이것을 곱한 것이다.
    float scale = 1.0f;
    // 창의 크기다. 탭이 많은 창은 Paint 전에 키운다.
    Vec2 size = Size;

    bool SetRoot(const SharedPtr<ui::Element>& content) noexcept {
        auto host = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!host || !host.Value()->TryAddChild(content)) {
            return false;
        }

        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(size, {.m00 = scale, .m11 = scale}), scale));
    }

    bool Send(ui::PointerEventType type, Vec2 at,
              input::MouseButton button = input::MouseButton::Left, uint8 clickCount = 1) noexcept {
        ui::PointerEvent event{type, at};
        event.button = button;
        event.clickCount = clickCount;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Down(Vec2 at) noexcept {
        return Send(ui::PointerEventType::Down, at);
    }

    bool MoveTo(Vec2 at) noexcept {
        return Send(ui::PointerEventType::Move, at);
    }

    bool Up(Vec2 at) noexcept {
        return Send(ui::PointerEventType::Up, at);
    }

    bool Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(ui::PointerEventType::Down, at, button) &&
               Send(ui::PointerEventType::Up, at, button);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    SharedPtr<ui::TextShaper> MakeShaper() noexcept {
        auto made = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        return made ? SharedPtr<ui::TextShaper>(made.Value()) : SharedPtr<ui::TextShaper>{};
    }
};

struct GridViewBench : GridBenchBase {
    SharedPtr<AnimationBlendGridView> view;

    ~GridViewBench() noexcept {
        if (view) {
            view->SetSource(nullptr);
        }
    }

    // 두 축과 표본 다섯이다.
    bool Make(bool readOnly = false) noexcept {
        return blend.TwoAxes() && blend.FiveSamples() && MakeView(readOnly);
    }

    bool MakeView(bool readOnly = false) noexcept {
        auto made = SharedPtr<AnimationBlendGridView>::TryMake(allocator, allocator, MakeShaper());
        if (!made || !made.Value()->Initialize({.source = &blend, .readOnly = readOnly})) {
            return false;
        }

        view = made.Value();
        return SetRoot(view);
    }

    // 프레임 하나가 지난 것과 같다.
    bool Refresh() noexcept {
        view->Refresh();
        return Paint();
    }

    Vec2 Place(double x, double y) const noexcept {
        return view->Transform().ToLocal({x, y}, view->Transform().Area());
    }

    usize PaintedBoxes() noexcept {
        // 받는 쪽이 없으면 그림 자리가 기록되지 않는다.
        test::GraphViewTestIconProbe icons;
        ui::PaintList list(allocator);
        list.SetVectorImageResolver(&icons);
        CHECK(view->OnPaint(list, 0));
        return list.Boxes().Size();
    }
};

} // namespace rocks::editor::animation_blend_grid_test_support
