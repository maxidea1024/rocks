#pragma once

#include "../Private/Curves/AnimationCurveCommands.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

// 커브의 줄, 명령, 편집기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition 13.16.9절).
namespace rocks::editor::animation_curve_test_support {

using namespace animation_composition_commands_test_support;

// 커브 Speed(0초에 0, 2초에 1 — 시간을 늘이는 커브)와 메타데이터 Glow가 있다. 컴포지션은 2.5초다.
struct CurveBench : CommandsBench {
    CurveBench() noexcept {
        ready = ready && assets.Modify([this](AnimationComposition& composition) noexcept {
            Allocator& allocator = composition.curves.GetAllocator();
            ClipCurve speed(allocator);
            speed.name = assets.N("Speed");
            ClipCurve glow(allocator);
            glow.name = assets.N("Glow");
            glow.metadata = true;
            composition.timeStretchCurve = assets.N("Speed");
            return speed.curve.TryAddKey(0.0f, 0.0f).IsOk() &&
                   speed.curve.TryAddKey(2.0f, 1.0f).IsOk() &&
                   glow.curve.TryAddKey(0.0f, 1.0f).IsOk() &&
                   composition.curves.TryPushBack(Move(speed)).IsOk() &&
                   composition.curves.TryPushBack(Move(glow)).IsOk();
        }) && Refresh();
        steps = ready ? Steps() : 0;
    }

    AnimationCurveCommands& Commands() const noexcept {
        return *commands->Curves();
    }

    const AnimationCurveDraft& Curves() noexcept {
        return Draft().Curves();
    }

    uint32 Number(uint32 curve) noexcept {
        (void)assets.edits.Revision();
        return assets.edits.CurveNumber(curve);
    }

    // 커브의 이름이 차례로 names(쉼표로 이은 글)인지다.
    bool HasCurves(StringView names) noexcept {
        StringBuilder<> found(screen.allocator);
        const AnimationCurveDraft& curves = Curves();
        for (uint32 index = 0; index < curves.CurveCount(); ++index) {
            const Text name = assets.edits.NameText(curves.Curve(index)->name);
            if (!found.TryAppend(index > 0 ? StringView(",") : StringView("")) ||
                !found.TryAppend(name.SourcePattern())) {
                return false;
            }
        }

        return found.View() == names;
    }

    usize steps = 0;
};

} // namespace rocks::editor::animation_curve_test_support
