#include <Ignis/PreviewStationaryLight.h>

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <World/World.h>

#include "../Validity/UnbuiltComponents.h"
#include "LightValues.h"

// 보기 모드 Stationary Light Overlap의 미리보기 채널이다(Docs/Design/Ignis 14.19.4절). 추출의 광원
// 부분(ExtractWorld.cpp CollectLight, ExtractAssemble.cpp AssembleLights)과 같은 값·순서를 쓴다.
namespace rocks {

namespace PreviewStationaryLight_cpp {

namespace {

// UE_DELTA다(FLinearColor::IsAlmostBlack).
constexpr float BlackSquaredColor = 0.00001f;

// 후보 하나다.
struct Candidate {
    BakeLight light;
    PreviewStationaryLight preview;
};

bool IsBlack(const BakeLight& light) noexcept {
    const LinearColor color = light.color * light.brightness;
    return color.r * color.r < BlackSquaredColor && color.g * color.g < BlackSquaredColor &&
           color.b * color.b < BlackSquaredColor;
}

// UE RenderLightArrayForOverlapViewmode가 그리는 광원인지다. 반지름이 0이면 렌더 장면에 없다.
bool IsCounted(const BakeLight& light) noexcept {
    return light.castShadow && !IsBlack(light) &&
           (light.type == BakeLightType::Directional || light.attenuationRadius > 0.0f);
}

PreviewStationaryLight PreviewOf(ObjectHandle component, const BakeLight& light,
                                 const Vec3d& worldPosition) noexcept {
    PreviewStationaryLight preview;
    preview.component = component;
    preview.type = light.type;
    preview.position = worldPosition;
    preview.direction = Vec3d(light.direction).NormalizedOr(preview.direction);
    preview.isCounted = IsCounted(light);
    if (light.type != BakeLightType::Directional) {
        preview.attenuationRadius = light.attenuationRadius;
    }

    if (light.type == BakeLightType::Spot) {
        preview.cosOuterConeAngle = math::Cos(math::DegreesToRadians(light.outerConeAngle));
    }

    return preview;
}

Result<void> CollectLight(World& world, Allocator& allocator, ObjectHandle component,
                          Array<Candidate>& candidates) noexcept {
    // 추출처럼 곧 없어질 컴포넌트는 뺀다.
    if (world.IsPendingDestroy(component) ||
        !bake_extract::IsBakeLightComponent(world, component)) {
        return Result<void>::Success();
    }

    bake_extract::LightValues values;
    if (auto read = bake_extract::ReadLightValues(world, component, values); !read) {
        return read;
    }

    if (!values.bakeable || !values.hasIntensity || !IsShadowChannelCandidate(values.light)) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    // 겹침 판정은 원점과 상관없다. 월드 원점을 쓴다.
    values.light.key = key.Value();
    bake_extract::SetBakeLightPosition(values.light, values.worldPosition);
    Candidate candidate;
    candidate.preview = PreviewOf(component, values.light, values.worldPosition);
    candidate.light = Move(values.light);
    return candidates.TryPushBack(Move(candidate));
}

// 파괴 대기가 아닌 Level의 Actor인지다.
bool IsInLiveLevel(const World& world, ObjectHandle actor) noexcept {
    auto level = world.GetActorLevel(actor);
    if (!level) {
        return false;
    }

    auto pending = world.IsLevelPendingDestroy(level.Value());
    return pending && !pending.Value();
}

// 끌어 놓기의 미리보기 Actor인지다. 굽기처럼 뺀다(World::ForEachActor는 넘기지 않는다).
bool IsPreviewActor([[maybe_unused]] const World& world,
                    [[maybe_unused]] ObjectHandle actor) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return world.IsEditorPreviewActor(actor);
#else
    return false;
#endif
}

// World의 모든 Actor에서 후보를 모은다.
Result<void> CollectWorldLights(World& world, Allocator& allocator,
                                Array<Candidate>& candidates) noexcept {
    Array<ObjectHandle> actors(allocator);
    Result<void> listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed && IsInLiveLevel(world, actor)) {
            listed = actors.TryPushBack(actor);
        }
    });
    if (!listed) {
        return listed;
    }

    Array<ObjectHandle> components(allocator);
    for (const ObjectHandle actor : actors) {
        if (auto live = bake_validity::ListLiveComponents(world, actor, components); !live) {
            return live;
        }

        for (const ObjectHandle component : components) {
            if (auto collected = CollectLight(world, allocator, component, candidates);
                !collected) {
                return collected;
            }
        }
    }

    return Result<void>::Success();
}

// 받은 광원에서 후보를 모은다. World 전체를 볼 때와 같은 것을 뺀다.
Result<void> CollectListedLights(World& world, Allocator& allocator,
                                 Span<const ObjectHandle> components,
                                 Array<Candidate>& candidates) noexcept {
    // 같은 광원이 두 번 들어가면 자기와 겹쳐 채널을 하나 더 쓴다.
    HashSet<ObjectHandle> seen(allocator);
    for (const ObjectHandle component : components) {
        const ObjectHandle actor = world.GetOwningActor(component);
        if (actor.IsNull() || seen.Contains(component) || world.IsPendingDestroy(actor) ||
            world.IsTransientActor(actor) || IsPreviewActor(world, actor) ||
            !IsInLiveLevel(world, actor)) {
            continue;
        }

        if (auto added = seen.Add(component); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto collected = CollectLight(world, allocator, component, candidates); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

// 후보를 굽기의 순서로 놓고 채널을 준다.
Result<void> AssignChannels(Array<Candidate>& candidates,
                            Array<PreviewStationaryLight>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    // 채널은 광원 번호 순서에 기댄다. 후보만 남겨도 후보 사이의 순서는 추출과 같다.
    algo::Sort(candidates.View(), [](const Candidate& left, const Candidate& right) noexcept {
        return LightBakeKeyLess(left.light.key, right.light.key);
    });
    BakeScene scene(allocator);
    Array<PreviewStationaryLight> lights(allocator);
    if (!scene.lights.TryReserve(candidates.Size()) || !lights.TryReserve(candidates.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (Candidate& candidate : candidates) {
        (void)scene.lights.TryPushBack(Move(candidate.light));
        (void)lights.TryPushBack(candidate.preview);
    }

    auto channels = AssignShadowChannels(scene, allocator);
    if (!channels) {
        return Result<void>::Failure(channels.Error());
    }

    for (usize index = 0; index < lights.Size(); ++index) {
        lights[index].channel = channels.Value()[index];
    }

    out = Move(lights);
    return Result<void>::Success();
}

} // namespace

} // namespace PreviewStationaryLight_cpp

Result<void> AssignPreviewShadowChannels(World& world,
                                         Array<PreviewStationaryLight>& out) noexcept {
    using namespace PreviewStationaryLight_cpp;
    out.Clear();
    Array<Candidate> candidates(out.GetAllocator());
    auto collected = CollectWorldLights(world, out.GetAllocator(), candidates);
    return collected ? AssignChannels(candidates, out) : Move(collected);
}

Result<void> AssignPreviewShadowChannels(World& world, Span<const ObjectHandle> components,
                                         Array<PreviewStationaryLight>& out) noexcept {
    using namespace PreviewStationaryLight_cpp;
    out.Clear();
    Array<Candidate> candidates(out.GetAllocator());
    auto collected = CollectListedLights(world, out.GetAllocator(), components, candidates);
    return collected ? AssignChannels(candidates, out) : Move(collected);
}

} // namespace rocks
