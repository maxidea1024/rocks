#include <World/Primitives/RenderVisualizerSlot.h>

#include <World/World.h>

// 시각화 컴포넌트의 렌더 장면 항목이다(Docs/Design/Renderer 39.5e절 RS13d2c).
namespace rocks {

Result<void> RenderVisualizerSlot::Create(World& world, ObjectHandle component,
                                          RenderVisualizerKind kind) noexcept {
    slot_ = SlotHandle{};
    RenderVisualizerScene* scene = world.GetRenderVisualizerScene();
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    auto added = scene->AddVisualizer(component, kind);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    slot_ = added.Value();
    return Result<void>::Success();
}

void RenderVisualizerSlot::Destroy(World* world) noexcept {
    if (!slot_.IsNull() && world != nullptr) {
        if (RenderVisualizerScene* scene = world->GetRenderVisualizerScene()) {
            scene->RemoveVisualizer(slot_);
        }
    }

    slot_ = SlotHandle{};
}

} // namespace rocks
