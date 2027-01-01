#pragma once

#include "../../../Engine/Source/Editor/GraphView/Tests/GraphViewTestShaper.h"
#include "BenchGraph.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <GraphView/GraphViewTransform.h>
#include <Localization/TextContext.h>
#include <Platform/Clock.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <stdio.h>

namespace rocks::graph_view_bench {

inline constexpr Vec2 BenchViewport{1600, 900};
inline constexpr uint32 Frames = 40;

inline double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1e-6;
}

// 되풀이 측정의 표본이다.
struct Samples {
    explicit Samples(Allocator& allocator) noexcept : values(allocator) {
    }

    // 표본의 가운데 값과 가장 큰 값을 쓴다.
    void Print(const char* name) noexcept {
        for (usize index = 1; index < values.Size(); ++index) {
            const uint64 value = values[index];
            usize at = index;
            for (; at > 0 && values[at - 1] > value; --at) {
                values[at] = values[at - 1];
            }

            values[at] = value;
        }

        if (values.IsEmpty()) {
            printf("  %-34s no samples\n", name);
            return;
        }

        printf("  %-34s median %9.3f ms, worst %9.3f ms\n", name,
               Milliseconds(values[values.Size() / 2]), Milliseconds(values.Last()));
        fflush(stdout);
    }

    Array<uint64> values;
};

// 창 없는 Application에 캔버스 하나를 둔 것이다.
struct Bench {
    explicit Bench(Allocator& memory, uint32 nodeCount) noexcept
        : allocator(memory), graph(memory, nodeCount), app(memory) {
    }

    bool Open() noexcept {
        auto made = editor::GraphMutatorModel::TryMake(allocator, graph.document, graph.layout,
                                                       graph.registry, graph.ids);
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!graph.ok || !made || !shaper) {
            return false;
        }

        auto element = SharedPtr<editor::GraphCanvas>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!element || !overlay || !overlay.Value()->TryAddChild(element.Value())) {
            return false;
        }

        model = made.Value();
        canvas = element.Value();
        app.SetClock(clock.Function());
        app.SetTextContextProvider(&text);
        app.SetRoot(overlay.Value());
        const uint64 started = platform::MonotonicNanoseconds();
        if (!canvas->SetModel(model) || !Paint()) {
            return false;
        }

        printf("  %-34s        %9.3f ms\n", "open",
               Milliseconds(platform::MonotonicNanoseconds() - started));
        canvas->SetView(editor::GraphViewTransform{});
        return Paint();
    }

    bool Paint() noexcept {
        clock.Advance(1.0 / 60.0);
        app.BeginFrame();
        return static_cast<bool>(app.SynthesizePointerMoves()) &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(BenchViewport, {}), 1));
    }

    bool Pointer(ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app.RoutePointer(event));
    }

    // step(frame)을 Frames번 재서 쓴다.
    template <typename Step>
    bool Measure(const char* name, Step&& step) noexcept {
        return MeasureOnly(
            name, [](uint32) noexcept { return true; }, step, [](uint32) noexcept { return true; });
    }

    // before(frame)과 after(frame)은 재지 않고 step(frame)만 잰다.
    template <typename Before, typename Step, typename After>
    bool MeasureOnly(const char* name, Before&& before, Step&& step, After&& after) noexcept {
        Samples samples(allocator);
        for (uint32 frame = 0; frame < Frames; ++frame) {
            if (!before(frame)) {
                return false;
            }

            const uint64 started = platform::MonotonicNanoseconds();
            const bool stepped = step(frame);
            const uint64 elapsed = platform::MonotonicNanoseconds() - started;
            if (!stepped || !samples.values.TryPushBack(elapsed) || !after(frame)) {
                return false;
            }
        }

        samples.Print(name);
        return true;
    }

    // 노드 제목 안의 패널 점이다.
    Vec2 Grab(Guid node) const noexcept {
        const Optional<Box2<float>> bounds = canvas->NodeBounds(node);
        return bounds ? canvas->View().GraphToPanel(bounds->min + Vec2{12, 6}) : Vec2{};
    }

    Allocator& allocator;
    BenchGraph graph;
    // app보다 먼저 만들어 늦게 부서진다(app이 시계 delegate와 문구 문맥 포인터를 쥔다).
    SourceTextContextProvider text;
    ui::ManualClock clock;
    SharedPtr<editor::GraphMutatorModel> model;
    SharedPtr<editor::GraphCanvas> canvas;
    ui::Application app;
};

} // namespace rocks::graph_view_bench
