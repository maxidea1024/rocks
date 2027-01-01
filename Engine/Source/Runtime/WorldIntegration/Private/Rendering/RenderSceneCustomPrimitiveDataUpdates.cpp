#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Memory/FrameArena.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>
#include <RenderData/SceneChangeList.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

// 컴포넌트의 custom primitive data를 장면에 보내는 길이다(Docs/Design/Renderer 58.7절). 값은
// packet을 만들 때 한 번 읽어 프레임 arena에 복사한다.
namespace rocks {

void RenderSceneSubsystem::MarkCustomPrimitiveDataDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->customDataDirty = true;
        if (primitive->predecessor != NoPrimitive) {
            primitives_[primitive->predecessor].customDataDirty = true;
        }
    }
}

Result<void>
RenderSceneSubsystem::BuildCustomPrimitiveDataUpdates(FrameArena& arena,
                                                      render::SceneChangeList& out) noexcept {
    // 이번 packet에 추가하거나 빼는 인스턴스는 갱신이 필요 없다. 메시를 바꾸는 동안에는 화면의 행을
    // 가진 앞 프리미티브가 보낸다.
    const auto isUpdated = [](const Primitive& primitive) noexcept {
        return primitive.customDataDirty && primitive.addSent && !primitive.removeInFlight &&
               primitive.state == PrimitiveState::Live;
    };
    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += isUpdated(primitive) ? 1u : 0u;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderCustomPrimitiveDataUpdate>(capacity);
    auto values =
        arena.TryNewArray<float>(capacity * PrimitiveComponent::MaxCustomPrimitiveDataFloats);
    if (!updates || !values) {
        return Result<void>::Failure(!updates ? updates.Error() : values.Error());
    }

    usize count = 0;
    usize used = 0;
    for (Primitive& primitive : primitives_) {
        if (!isUpdated(primitive)) {
            continue;
        }

        primitive.customDataDirty = false;
        // 사라진 컴포넌트의 행은 곧 빠진다.
        (void)world_->With<PrimitiveComponent>(
            primitive.component, [&](const PrimitiveComponent& component) noexcept {
                const Span<const float> source = component.CustomPrimitiveData();
                const Span<float> target = values.Value().Slice(used, source.Size());
                for (usize index = 0; index < source.Size(); ++index) {
                    target[index] = source[index];
                }

                updates.Value()[count].id = primitive.instance;
                updates.Value()[count].values = Span<const float>(target.Data(), target.Size());
                used += source.Size();
                ++count;
                primitive.customDataInFlight = true;
            });
    }

    out.customPrimitiveDataUpdates =
        Span<const render::RenderCustomPrimitiveDataUpdate>(updates.Value().Data(), count);
    return Result<void>::Success();
}

} // namespace rocks
