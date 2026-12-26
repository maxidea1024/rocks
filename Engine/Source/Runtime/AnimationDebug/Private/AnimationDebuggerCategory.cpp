#include "AnimationDebuggerCategory.h"

#include <Core/Math/Color.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/Component.generated.h>
#include <World/ObjectName.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationDescription.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks::animation_debug {

namespace {

// 부분의 이름이고 AnimationDebuggerCategory::Part의 차례다.
constexpr StringView AnimationPartNames[] = {"Nodes", "Playbacks", "Compositions", "States",
                                             "Curves"};
constexpr Color AnimationOffColor(128, 128, 128);
constexpr usize MeshNameBytes = 128;

Color ColorOf(SkeletalMeshAnimationLine::Kind kind) noexcept {
    switch (kind) {
    case SkeletalMeshAnimationLine::Kind::Title:
        return Color::White();
    case SkeletalMeshAnimationLine::Kind::Item:
        return Color::Yellow();
    case SkeletalMeshAnimationLine::Kind::Leading:
        return Color::Green();
    case SkeletalMeshAnimationLine::Kind::Idle:
        return AnimationOffColor;
    case SkeletalMeshAnimationLine::Kind::Failed:
        return Color::Red();
    }

    return Color::White();
}

} // namespace

AnimationDebuggerCategory::AnimationDebuggerCategory(Allocator& allocator) noexcept
    : meshes_(allocator), text_(allocator), lines_(allocator) {
}

Span<const GameplayDebuggerKey> AnimationDebuggerCategory::Keys() noexcept {
    // Shift와 숫자는 Abilities 항목이 쓴다. 두 항목을 함께 켜 놓고 본다.
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::Digit1, .alt = true, .help = "Show or hide the graph nodes"},
        {.key = input::Key::Digit2, .alt = true, .help = "Show or hide the playbacks"},
        {.key = input::Key::Digit3, .alt = true, .help = "Show or hide the compositions"},
        {.key = input::Key::Digit4,
         .alt = true,
         .help = "Show or hide the parameters, layers and state machines"},
        {.key = input::Key::Digit5, .alt = true, .help = "Show or hide the curves"}};
    static_assert(sizeof(keys) / sizeof(keys[0]) == PartCount);
    return Span<const GameplayDebuggerKey>(keys);
}

void AnimationDebuggerCategory::OnKey(const GameplayDebuggerContext&, usize key) noexcept {
    if (key < PartCount) {
        shown_[key] = !shown_[key];
    }
}

void AnimationDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                        GameplayDebuggerReport& out) noexcept {
    if (!FindMeshes(context.world, context.target)) {
        out.MarkIncomplete();
        return;
    }

    if (meshes_.IsEmpty()) {
        out.Line().Text("Skeletal mesh: ").Value("none");
        return;
    }

    AddParts(out);
    for (const ObjectHandle mesh : meshes_) {
        if (meshes_.Size() > 1) {
            char buffer[MeshNameBytes];
            FixedStringBuilder name(buffer);
            AppendObjectName(context.world, mesh, name);
            out.Line().Text("Skeletal mesh: ").Value(name.View());
        }

        AddMesh(context.world, mesh, out);
    }
}

void AnimationDebuggerCategory::AddParts(GameplayDebuggerReport& out) const noexcept {
    GameplayDebuggerLine line = out.Line();
    for (usize part = 0; part < PartCount; ++part) {
        line.Text(part == 0 ? "[Alt+" : "  [Alt+")
            .Text(part + 1)
            .Text("] ")
            .Colored(shown_[part] ? Color::Green() : AnimationOffColor, AnimationPartNames[part]);
    }
}

bool AnimationDebuggerCategory::FindMeshes(World& world, ObjectHandle actor) noexcept {
    meshes_.Clear();
    // 사라진 Actor면 컴포넌트가 없는 것과 같다.
    const Result<uint32> count = world.GetComponents(actor, {});
    if (!count) {
        return true;
    }

    if (!meshes_.TryResize(count.Value()) || !world.GetComponents(actor, meshes_.View())) {
        return false;
    }

    usize kept = 0;
    for (const ObjectHandle component : meshes_) {
        if (!world.IsPendingDestroy(component) &&
            world.With<SkeletalMeshComponent>(component,
                                              [](const SkeletalMeshComponent&) noexcept {})) {
            meshes_[kept++] = component;
        }
    }

    // 줄이는 것은 실패하지 않는다.
    return meshes_.TryResize(kept).IsOk();
}

void AnimationDebuggerCategory::AddMesh(World& world, ObjectHandle mesh,
                                        GameplayDebuggerReport& out) noexcept {
    text_.Clear();
    lines_.Clear();
    const SkeletalMeshAnimationDescription parts{.states = Shows(Part::States),
                                                 .playbacks = Shows(Part::Playbacks),
                                                 .nodes = Shows(Part::Nodes),
                                                 .compositions = Shows(Part::Compositions),
                                                 .curves = Shows(Part::Curves)};
    const Result<void> described = world.With<SkeletalMeshComponent>(
        mesh, [&](const SkeletalMeshComponent& component) noexcept {
            return component.DescribeAnimation(text_, parts, &lines_);
        });
    if (!described) {
        out.MarkIncomplete();
    }

    for (const SkeletalMeshAnimationLine& line : lines_) {
        out.Line().Colored(ColorOf(line.kind), text_.View().SliceBytes(line.begin, line.size));
    }
}

} // namespace rocks::animation_debug
