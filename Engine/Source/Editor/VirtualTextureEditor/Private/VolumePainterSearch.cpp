// 볼륨에 그리는 물체를 나눠 찾는 일(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "VirtualTextureEditorAllocator.h"
#include "VolumePainterSearch.h"
#include "VolumePrimitives.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Object/ObjectAccessContext.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// Actor마다 돌려쓰는 칸이다.
struct PainterScratch {
    PainterScratch() noexcept
        : components(VirtualTextureEditorAllocator()), primitives(VirtualTextureEditorAllocator()) {
    }

    Array<ObjectHandle> components;
    Array<ObjectHandle> primitives;
};

// actor에 volume의 범위에 닿고 texture에 그리는 물체가 있는지다.
Result<bool> PaintsVolume(World& world, AssetId texture,
                          const render::RuntimeVirtualTextureSpace& volume, ObjectHandle actor,
                          PainterScratch& scratch) noexcept {
    VolumeSources sources;
    sources.texture = texture;
    scratch.primitives.Clear();
    if (auto collected =
            CollectActorPrimitives(world, sources, actor, scratch.components, scratch.primitives);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    const Box<double> range(Vec3d::Zero(), volume.size);
    for (const ObjectHandle primitive : scratch.primitives) {
        auto canDraw = CanDrawToVirtualTexture(world, primitive);
        if (!canDraw) {
            return canDraw;
        }

        if (!canDraw.Value()) {
            continue;
        }

        auto touches = world.With<SceneComponent>(primitive, [&](SceneComponent& at) noexcept {
            const ComponentBounds& bounds = at.Bounds();
            // 아직 읽지 않은 메시는 크기가 0이다. 닿는지 모르므로 그리는 것으로 본다.
            return Result<bool>::Success(
                bounds.boxExtent == Vec3d::Zero() ||
                render::RuntimeVirtualTextureSpace::Overlaps(range, volume.ToLocal(bounds)));
        });
        if (!touches || touches.Value()) {
            return touches;
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

void VolumePainterSearch::Restart() noexcept {
    painter_ = {};
    nextActor_ = 0;
    passes_ = 0;
}

Result<VolumePainterState> VolumePainterSearch::Step(World& world, const VolumePainterQuery& query,
                                                     Span<const ObjectHandle> actors,
                                                     usize& budget) noexcept {
    using StateResult = Result<VolumePainterState>;
    ObjectAccessScope scope(world.Access());
    const render::RuntimeVirtualTextureSpace volume(query.localToWorld);
    PainterScratch scratch;
    if (!painter_.IsNull()) {
        const auto paints = PaintsVolume(world, query.texture, volume, painter_, scratch);
        if (paints && paints.Value()) {
            query_ = query;
            return StateResult::Success(VolumePainterState::Found);
        }

        // 지워졌거나 더는 그리지 않는다.
        Restart();
    }

    // Actor가 늘거나 줄면 보던 자리가 밀린다.
    if (query != query_ || actors.Size() != actorCount_) {
        Restart();
        query_ = query;
        actorCount_ = actors.Size();
    }

    const usize end = nextActor_ + math::Min(budget, actors.Size() - nextActor_);
    for (; nextActor_ < end; ++nextActor_) {
        --budget;
        auto paints = PaintsVolume(world, query.texture, volume, actors[nextActor_], scratch);
        if (!paints && !IsGoneObject(paints.Error())) {
            return StateResult::Failure(paints.Error());
        }

        if (paints && paints.Value()) {
            const ObjectHandle found = actors[nextActor_];
            Restart();
            painter_ = found;
            return StateResult::Success(VolumePainterState::Found);
        }
    }

    if (nextActor_ >= actors.Size()) {
        nextActor_ = 0;
        ++passes_;
    }

    return StateResult::Success(passes_ > 0 ? VolumePainterState::None
                                            : VolumePainterState::Unknown);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
