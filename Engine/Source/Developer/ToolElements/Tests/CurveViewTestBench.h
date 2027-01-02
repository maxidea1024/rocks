#pragma once

#include "DrawnTextShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/TangentCurveSource.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Tests/RichTextTestSupport.h>

// 곡선 화면 시험이 함께 쓰는 화면과 소스다(CurveViewTests·CurveTangentTests).

namespace rocks::ui::curve_test_support {

inline constexpr Vec2 CurveViewport{400, 200};

inline bool Near(double value, double expected, double tolerance = 1e-5) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// 편집 묶음을 센다.
struct EditLog final : EditListener {
    void BeginEdit(const Text&) noexcept override {
        CHECK(!open);
        open = true;
        ++begun;
    }

    void EndEdit(bool applied) noexcept override {
        CHECK(open);
        open = false;
        ++(applied ? kept : dropped);
    }

    bool open = false;
    int32 begun = 0;
    int32 kept = 0;
    int32 dropped = 0;
};

// 쓰기를 종류별로 센다. 쓰기는 편집 묶음 안에서만 일어나야 한다.
class LoggedSource final : public TangentCurveSource {
public:
    LoggedSource(Allocator& allocator, TangentCurve& curve, const EditLog& log) noexcept
        : TangentCurveSource(allocator, curve, Text::FromValue("Curve"), LinearColor::White()),
          log_(log) {
    }

    int32 interactive = 0;
    int32 final = 0;

protected:
    void OnChanged(EditChange change) noexcept override {
        CHECK(!guarded || log_.open);
        ++(change == EditChange::Interactive ? interactive : final);
    }

public:
    bool guarded = false;

private:
    const EditLog& log_;
};

// 400×200 화면에 시간 0–10, 값 -1–1을 보인다: 시간 1 = 40 px, 값 1 = 100 px.
struct Bench {
    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    TangentCurve curves[2]{TangentCurve(allocator), TangentCurve(allocator)};
    LoggedSource first{allocator, curves[0], log};
    LoggedSource second{allocator, curves[1], log};
    SharedPtr<CurveView> view;
    CurveId a = CurveId::None;
    CurveId b = CurveId::None;
    // 만들기 전에 켜면 글마다 그림 하나를 그린다.
    bool drawsText = false;
    // 만들기 전에 채우면 이 클립보드를 쓴다.
    Platform platform{};

    static bool AddKey(LoggedSource& source, double time, double value,
                       CurveInterp interp = CurveInterp::Linear) noexcept {
        CurveKeyShape shape;
        shape.interp = interp;
        return source.AddKey(time, value, shape).IsOk();
    }

    // a: (2, 0) (5, 0.5) (8, 0). b: (2, -0.5) (8, -0.5).
    bool Make() noexcept {
        auto plain = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto drawn = SharedPtr<DrawnTextShaper>::TryMake(allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!plain || !drawn || !host) {
            return false;
        }

        SharedPtr<TextShaper> shaper = plain.Value();
        if (drawsText) {
            shaper = drawn.Value();
        }

        auto made = SharedPtr<CurveView>::TryMake(allocator, allocator, shaper);
        if (!made ||
            !made.Value()->Initialize({.fontSize = 8, .listener = &log, .platform = platform}) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        if (!AddKey(first, 2, 0) || !AddKey(first, 5, 0.5) || !AddKey(first, 8, 0) ||
            !AddKey(second, 2, -0.5) || !AddKey(second, 8, -0.5)) {
            return false;
        }

        auto addedA = view->AddCurve(first);
        auto addedB = view->AddCurve(second);
        if (!addedA || !addedB || !view->SetView({0, 10}, {-1, 1})) {
            return false;
        }

        a = addedA.Value();
        b = addedB.Value();
        first.interactive = first.final = second.interactive = second.final = 0;
        first.guarded = second.guarded = true;
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(CurveViewport, {}), 1));
    }

    Vec2 At(double time, double value) const noexcept {
        return view->Space().ToPixel(time, value);
    }

    bool Send(PointerEventType type, Vec2 at, input::MouseButton button = input::MouseButton::Left,
              float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, at, button) && Send(PointerEventType::Up, at, button);
    }

    bool Drag(Vec2 from, Vec2 to, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, from, button) &&
               Send(PointerEventType::Move, to, button) && Send(PointerEventType::Up, to, button);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Tap(input::Key key) noexcept {
        return Key(key) && Key(key, false) && Paint();
    }

    CurveKeyRef KeyAt(CurveSource& source, usize index) noexcept {
        Array<CurveKeyView> keys(allocator);
        CHECK(source.ReadKeys(keys));
        CHECK(index < keys.Size());
        return {&source == &first ? a : b,
                index < keys.Size() ? keys[index].handle : CurveKeyHandle{}};
    }
};

} // namespace rocks::ui::curve_test_support
