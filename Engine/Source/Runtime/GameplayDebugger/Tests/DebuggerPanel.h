#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/ObjectName.h>
#include <World/World.h>

#include <cstdio>

// 항목 하나를 디버거 없이 만들어 보고서를 보는 도우미다(Docs/Design/GameplayDebugger 4.7절). 항목을
// 가진 모듈들의 시험이 함께 쓴다.
namespace rocks::test::gameplay_debugger_test {

// 줄의 글을 이어 out에 담는다.
inline void ReadLine(const DebugTextBatch& texts, usize line, StringBuilderBase& out) noexcept {
    for (const DebugTextRun& run : texts.RunsOf(texts.Lines()[line])) {
        out.Append(texts.TextOf(run));
    }
}

// 항목 하나와 그 보고서다.
struct DebuggerPanel {
    // types의 항목 name을 만든다. 없으면 Fatal이다.
    DebuggerPanel(Span<const GameplayDebuggerCategoryType> types, StringView name) noexcept
        : report(allocator) {
        for (const GameplayDebuggerCategoryType& type : types) {
            if (type.name == name) {
                if (auto made = type.create(allocator)) {
                    category = Move(made.Value());
                }
            }
        }

        if (!category) {
            platform::Fatal("The debugger category does not exist");
        }
    }

    void Collect(World& world, ObjectHandle target, ObjectHandle player = {}) noexcept {
        report.Clear();
        category->Collect(ContextOf(world, target, player), report);
        CHECK(!report.IsIncomplete());
    }

    void Press(World& world, ObjectHandle target, usize key) noexcept {
        category->OnKey(ContextOf(world, target, {}), key);
    }

    GameplayDebuggerContext ContextOf(World& world, ObjectHandle target,
                                      ObjectHandle player) const noexcept {
        return GameplayDebuggerContext{.world = world,
                                       .player = player,
                                       .playerPawn = playerPawn,
                                       .target = target,
                                       .viewLocation = viewLocation,
                                       .viewDirection = Vec3d(1.0, 0.0, 0.0)};
    }

    usize LineCount() const noexcept {
        return report.Texts().Lines().Size();
    }

    // line번째 줄이 format의 {}에 args를 넣은 것과 같은지다. 다르면 줄을 출력한다.
    template <class... Args>
    bool Says(usize line, StringView format, const Args&... args) noexcept {
        StringBuilder<> expected(allocator);
        expected.AppendFormat(format, args...);
        StringBuilder<> found(allocator);
        if (line < LineCount()) {
            ReadLine(report.Texts(), line, found);
        }

        const bool same = found.View() == expected.View();
        if (!same) {
            printf("  line %u is\n%.*s\n", static_cast<unsigned>(line),
                   static_cast<int>(found.View().ByteCount()), found.View().Data());
        }

        return same;
    }

    // prefix로 시작하는 첫 줄이다. 없으면 LineCount()다.
    usize FindLine(StringView prefix) const noexcept {
        for (usize line = 0; line < LineCount(); ++line) {
            StringBuilder<> text(allocator);
            ReadLine(report.Texts(), line, text);
            if (text.View().StartsWith(prefix)) {
                return line;
            }
        }

        return LineCount();
    }

    // 글이 text인 첫 조각의 색이다. 없으면 투명한 검정이다.
    Color RunColor(usize line, StringView text) const noexcept {
        if (line < LineCount()) {
            for (const DebugTextRun& run : report.Texts().RunsOf(report.Texts().Lines()[line])) {
                if (report.Texts().TextOf(run) == text) {
                    return run.color;
                }
            }
        }

        return Color(0, 0, 0, 0);
    }

    // 자리가 location인 첫 글자다. 없으면 null이다.
    const DebugTextLabel* LabelAt(const Vec3d& location) const noexcept {
        for (const DebugTextLabel& label : report.Texts().Labels()) {
            if (label.location == location) {
                return &label;
            }
        }

        return nullptr;
    }

    // actor의 충돌 원기둥 꼭대기에 뜬 글자다. 없으면 null이다.
    const DebugTextLabel* LabelOver(World& world, ObjectHandle actor) const noexcept {
        const auto head = world.With<Actor>(actor, [](Actor& value) noexcept {
            double radius = 0.0;
            double halfHeight = 0.0;
            value.SimpleCollisionCylinder(radius, halfHeight);
            return value.ActorLocation() + Vec3d(0.0, 0.0, halfHeight);
        });
        for (const DebugTextLabel& label : report.Texts().Labels()) {
            if (head && label.location == head.Value()) {
                return &label;
            }
        }

        return nullptr;
    }

    bool HasLabel(World& world, ObjectHandle actor, StringView text, Color color) const noexcept {
        const DebugTextLabel* const label = LabelOver(world, actor);
        return label != nullptr && report.Texts().TextOf(*label) == text && label->color == color;
    }

    usize CountShapes(GameplayDebuggerShapeKind kind) const noexcept {
        usize count = 0;
        for (const GameplayDebuggerShape& shape : report.Shapes()) {
            count += shape.kind == kind ? 1 : 0;
        }

        return count;
    }

    // kind의 index번째 도형이다. 없으면 null이다.
    const GameplayDebuggerShape* Shape(GameplayDebuggerShapeKind kind, usize index) const noexcept {
        for (const GameplayDebuggerShape& shape : report.Shapes()) {
            if (shape.kind == kind && index-- == 0) {
                return &shape;
            }
        }

        return nullptr;
    }

    mutable SystemAllocator allocator;
    UniquePtr<GameplayDebuggerCategory> category;
    GameplayDebuggerReport report;
    // 항목에 넘기는 플레이어의 Pawn과 시점이다.
    ObjectHandle playerPawn;
    Vec3d viewLocation;
};

// 객체 이름의 글이다("Guard#12").
struct NameOf {
    NameOf(World& world, ObjectHandle object) noexcept : text(buffer) {
        AppendObjectName(world, object, text);
    }

    NameOf(const NameOf&) = delete;
    NameOf& operator=(const NameOf&) = delete;

    StringView View() const noexcept {
        return text.View();
    }

    char buffer[128];
    FixedStringBuilder text;
};

} // namespace rocks::test::gameplay_debugger_test
