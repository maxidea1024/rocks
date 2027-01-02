#include "SkeletalMeshPortResolve.h"

#include "SkeletalMeshPortSettings.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

// SkeletalMesh 포트의 컴포넌트·메시 찾기다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.4절 — UE GetSkinnedMesh 1610, FindActorSkelMeshComponent,
// ConvertToValid).
namespace rocks {

namespace skeletal_mesh_port_resolve_file {

namespace {

// 찾기 단계를 보는 모드인가(UE if … else if 사슬의 모드 조건).
bool UsesStep(PlumeSkeletalMeshSourceMode mode, PlumeSkeletalMeshSourceMode only) noexcept {
    return mode == PlumeSkeletalMeshSourceMode::Default || mode == only;
}

bool HasLoadedMesh(World& world, ObjectHandle component) noexcept {
    auto has = world.With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
        return static_cast<bool>(mesh.LoadedSkinnedMeshShared());
    });
    return has && has.Value();
}

// 클래스 검사다: optionalComponentClass(비면 SkeletalMeshComponent)의 인스턴스인가.
bool IsComponentClass(World& world, const SkeletalMeshPortSettings& settings,
                      ObjectHandle handle) noexcept {
    if (settings.componentClass.IsNull()) {
        return static_cast<bool>(
            world.With<SkeletalMeshComponent>(handle, [](SkeletalMeshComponent&) noexcept {}));
    }

    auto type = world.Objects().AcquireType(world.Access(), handle);
    return type && type.Value().IsA(settings.componentClass.Id()) &&
           world.With<SkinnedMeshComponent>(handle, [](SkinnedMeshComponent&) noexcept {});
}

// 태그 검사다: 칸이 비었거나 None이 있거나, 컴포넌트가 그 가운데 한 태그를 가진다. 태그 글은 World
// 이름표에서 찾는다(없는 이름이면 그 태그를 가진 컴포넌트가 없다).
bool HasAllowedTag(World& world, const SkeletalMeshPortSettings& settings,
                   ObjectHandle handle) noexcept {
    if (settings.anyTag) {
        return true;
    }

    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        return false;
    }

    auto has = world.With<Component>(handle, [&](Component& component) noexcept {
        for (const String& text : settings.componentTags) {
            auto tag = names->TryFind(text.View());
            if (tag && component.HasTag(tag.Value())) {
                return true;
            }
        }

        return false;
    });
    return has && has.Value();
}

// 고를 수 있는 컴포넌트인가(UE ConvertToValid — 9.21.4절): 살아 있고 클래스·태그가 맞고, 메시를
// 요구하면 로드 사본이 있다.
bool IsValidComponent(World& world, const SkeletalMeshPortSettings& settings, ObjectHandle handle,
                      bool requireMesh) noexcept {
    if (handle.IsNull() || handle.registry != world.Objects().HandleDomain()) {
        return false;
    }

    return IsComponentClass(world, settings, handle) &&
           (!requireMesh || HasLoadedMesh(world, handle)) && HasAllowedTag(world, settings, handle);
}

// component의 직접 자식을 차례로 visit에 건넨다(visit이 거짓을 돌려주면 멈춘다). 자식 목록은
// 빌린 동안만 유효하므로 걷기 전체가 빌림 안에서 돈다.
template <class Visit>
void ForEachChild(World& world, ObjectHandle component, Visit&& visit) noexcept {
    (void)world.With<SceneComponent>(component, [&visit](SceneComponent& scene) noexcept {
        for (const ObjectHandle child : scene.Children()) {
            if (!visit(child)) {
                return;
            }
        }
    });
}

// UE AppendDescendants 차례(EN SceneComponent.cpp 2202–2220): 직접 자식을 모두 본 뒤 자식마다
// 차례로 내려간다(A, B, A1, A2, A11, B1). 고를 수 있는 첫 컴포넌트(메시 요구)다.
ObjectHandle FirstValidDescendant(World& world, const SkeletalMeshPortSettings& settings,
                                  ObjectHandle component) noexcept {
    ObjectHandle found;
    ForEachChild(world, component, [&](ObjectHandle child) noexcept {
        if (IsValidComponent(world, settings, child, true)) {
            found = child;
            return false;
        }

        return true;
    });
    if (!found.IsNull()) {
        return found;
    }

    ForEachChild(world, component, [&](ObjectHandle child) noexcept {
        found = FirstValidDescendant(world, settings, child);
        return found.IsNull();
    });
    return found;
}

// UE FindActorSkelMeshComponent: SkeletalMeshActor의 컴포넌트가 고를 수 있으면 그것(메시 허락),
// 아니면(SkeletalMeshActor가 아니거나 클래스·태그가 맞지 않으면) root와 그 자손 가운데 고를 수
// 있는 첫 컴포넌트(메시 요구)다. withParents면 없을 때 자식 Actor의 부모 Actor에서 되풀이한다.
ObjectHandle FindInActor(World& world, const SkeletalMeshPortSettings& settings, ObjectHandle actor,
                         bool withParents) noexcept {
    auto owned = world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& meshActor) noexcept {
        return meshActor.SkeletalMeshComponentHandle();
    });
    if (owned && IsValidComponent(world, settings, owned.Value(), false)) {
        return owned.Value();
    }

    while (!actor.IsNull()) {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (root && !root.Value().IsNull()) {
            if (IsValidComponent(world, settings, root.Value(), true)) {
                return root.Value();
            }

            const ObjectHandle below = FirstValidDescendant(world, settings, root.Value());
            if (!below.IsNull()) {
                return below;
            }
        }

        actor = withParents ? world.ParentActorOf(actor) : ObjectHandle{};
    }

    return ObjectHandle{};
}

// 컴포넌트와 그 메시(로드 사본이 있을 때만)를 out에 둔다.
Result<void> ComponentMesh(World& world, ObjectHandle component,
                           SkeletalMeshPortFound& out) noexcept {
    out.component = component;
    Result<void> copied = Result<void>::Success();
    (void)world.With<SkinnedMeshComponent>(component, [&](SkinnedMeshComponent& mesh) noexcept {
        if (!mesh.LoadedSkinnedMeshShared() || mesh.GetSkinnedAsset().IsNull()) {
            return;
        }

        out.meshAsset = mesh.GetSkinnedAsset().asset;
        copied = out.meshPath.TryAssign(mesh.GetSkinnedAsset().objectPath.View());
    });
    return copied;
}

Result<void> SoftMesh(const SoftObjectRef<SkeletalMesh>& mesh,
                      SkeletalMeshPortFound& out) noexcept {
    out.meshAsset = mesh.asset;
    return out.meshPath.TryAssign(mesh.objectPath.View());
}

// 찾기 1(User 값 — 9.21.4절): SkeletalMeshComponent면 그것(살아 있기만 — 클래스·태그 검사 없음),
// Actor면 Actor에서 찾기, 그 밖 객체는 경고 뒤 없음, 비면 없음이다(UE
// Cast<USkeletalMeshComponent>).
Result<void> FromUserValue(const SkeletalMeshPortResolveInput& input,
                           SkeletalMeshPortFound& out) noexcept {
    const SkeletalMeshPortSettings& settings = *input.settings;
    if (input.users == nullptr) {
        return Result<void>::Success();
    }

    auto index = input.users->FindIndex(settings.meshParameter.View());
    if (!index) {
        return Result<void>::Success();
    }

    const ObjectHandle object = input.users->ObjectAt(index.Value());
    out.userObject = object;
    if (object.IsNull()) {
        return Result<void>::Success();
    }

    World* world = input.world;
    if (world == nullptr || input.users->ObjectSpaceAt(index.Value()) == PlumeObjectSpace::Asset ||
        object.registry != world->Objects().HandleDomain()) {
        out.userTypeMismatch = true;
        return Result<void>::Success();
    }

    if (world->With<SkeletalMeshComponent>(object, [](SkeletalMeshComponent&) noexcept {})) {
        return ComponentMesh(*world, object, out);
    }

    if (world->With<Actor>(object, [](Actor&) noexcept {})) {
        const ObjectHandle component = FindInActor(*world, settings, object, false);
        return component.IsNull() ? Result<void>::Success() : ComponentMesh(*world, component, out);
    }

    out.userTypeMismatch = true;
    return Result<void>::Success();
}

// 찾기 4: 효과 컴포넌트부터 Parent 사슬(자기 포함)을 올라가며 고를 수 있는 첫 컴포넌트(메시
// 허락), 없으면 사슬 뿌리 Actor에서 찾기다.
ObjectHandle FromAttachParent(World& world, const SkeletalMeshPortSettings& settings,
                              ObjectHandle effectComponent) noexcept {
    ObjectHandle node = effectComponent;
    ObjectHandle top = effectComponent;
    while (!node.IsNull()) {
        if (IsValidComponent(world, settings, node, false)) {
            return node;
        }

        top = node;
        auto parent = world.With<SceneComponent>(
            node, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        node = parent ? parent.Value() : ObjectHandle{};
    }

    auto owner = world.With<Component>(
        top, [](Component& component) noexcept { return component.GetOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return ObjectHandle{};
    }

    return FindInActor(world, settings, owner.Value(), true);
}

// 찾기 5: 효과 컴포넌트의 직접 자식 가운데 고를 수 있는 첫 컴포넌트(메시 요구)다.
ObjectHandle FromChildren(World& world, const SkeletalMeshPortSettings& settings,
                          ObjectHandle effectComponent) noexcept {
    ObjectHandle found;
    ForEachChild(world, effectComponent, [&](ObjectHandle child) noexcept {
        if (IsValidComponent(world, settings, child, true)) {
            found = child;
            return false;
        }

        return true;
    });
    return found;
}

// 효과 컴포넌트 Actor의 Level이다(원천 Actor 풀기의 referrer — 없으면 빈 handle).
ObjectHandle OwnerLevel(World& world, ObjectHandle effectComponent) noexcept {
    auto owner = world.With<Component>(
        effectComponent, [](Component& component) noexcept { return component.GetOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return ObjectHandle{};
    }

    auto level =
        world.With<Actor>(owner.Value(), [](Actor& actor) noexcept { return actor.GetLevel(); });
    return level ? level.Value() : ObjectHandle{};
}

// 찾기 2–5(User 값이 묶이지 않았을 때)다. 컴포넌트를 찾으면 out에 둔다.
Result<void> FromWorld(const SkeletalMeshPortResolveInput& input,
                       SkeletalMeshPortFound& out) noexcept {
    const SkeletalMeshPortSettings& settings = *input.settings;
    World& world = *input.world;
    const PlumeSkeletalMeshSourceMode mode = settings.sourceMode;
    ObjectHandle component;
    // UE else-if 사슬: 원천 컴포넌트가 살아 있거나 원천 Actor가 풀리면 거기서 끝난다(그 Actor에서
    // 아무것도 찾지 못해도 4·5를 보지 않는다).
    bool sourceStep = false;
    if (UsesStep(mode, PlumeSkeletalMeshSourceMode::Source)) {
        // 2: 원천 컴포넌트(살아 있으면 — 클래스·태그 검사 없음, UE SourceComponent.IsValid()).
        if (!settings.sourceComponent.IsNull() &&
            world.With<SkinnedMeshComponent>(settings.sourceComponent,
                                             [](SkinnedMeshComponent&) noexcept {})) {
            sourceStep = true;
            component = settings.sourceComponent;
        } else if (!settings.sourceActor.IsNull()) {
            // 3: 원천 Actor.
            auto ref = settings.sourceActor.ToRef(out.meshPath.GetAllocator());
            if (!ref) {
                return Result<void>::Failure(ref.Error());
            }

            const ObjectHandle actor =
                world.Resolve(ref.Value(), OwnerLevel(world, input.effectComponent));
            if (!actor.IsNull()) {
                sourceStep = true;
                component = FindInActor(world, settings, actor, false);
            }
        }
    }

    if (sourceStep) {
        return component.IsNull() ? Result<void>::Success() : ComponentMesh(world, component, out);
    }

    if (UsesStep(mode, PlumeSkeletalMeshSourceMode::AttachParent) &&
        !input.effectComponent.IsNull()) {
        component = FromAttachParent(world, settings, input.effectComponent);
    }

    if (component.IsNull() && mode == PlumeSkeletalMeshSourceMode::ChildrenOnly &&
        !input.effectComponent.IsNull()) {
        component = FromChildren(world, settings, input.effectComponent);
    }

    return component.IsNull() ? Result<void>::Success() : ComponentMesh(world, component, out);
}

} // namespace

} // namespace skeletal_mesh_port_resolve_file

Result<void> ResolveSkeletalMeshPortSource(const SkeletalMeshPortResolveInput& input,
                                           SkeletalMeshPortFound& out) noexcept {
    out.component = ObjectHandle{};
    out.meshAsset = AssetId{};
    out.meshPath.Clear();
    out.userObject = ObjectHandle{};
    out.userTypeMismatch = false;
    const SkeletalMeshPortSettings& settings = *input.settings;
    if (!settings.meshParameter.IsEmpty()) {
        // 1: 묶였으면 모드와 상관없이 그 길만 본다(2–5를 보지 않는다).
        if (auto user = skeletal_mesh_port_resolve_file::FromUserValue(input, out); !user) {
            return user;
        }
    } else if (input.world != nullptr) {
        if (auto world = skeletal_mesh_port_resolve_file::FromWorld(input, out); !world) {
            return world;
        }
    }

    if (!out.component.IsNull()) {
        // 컴포넌트를 찾으면 메시는 그 컴포넌트의 것이다(비거나 로드 중이어도 6·7을 보지 않는다).
        return Result<void>::Success();
    }

    // 6: 기본 메시.
    if (skeletal_mesh_port_resolve_file::UsesStep(settings.sourceMode,
                                                  PlumeSkeletalMeshSourceMode::DefaultMeshOnly) &&
        !settings.defaultMesh.IsNull()) {
        return skeletal_mesh_port_resolve_file::SoftMesh(settings.defaultMesh, out);
    }

    // 7: 편집 World의 미리보기 메시(모든 모드 — UE !IsGameWorld). 편집기 데이터 빌드가 아니면
    // previewMesh가 늘 비었다.
    World* world = input.world;
    const bool editorWorld = world != nullptr && (world->Kind() == WorldKind::Editor ||
                                                  world->Kind() == WorldKind::Preview);
    if (editorWorld && !settings.previewMesh.IsNull()) {
        return skeletal_mesh_port_resolve_file::SoftMesh(settings.previewMesh, out);
    }

    return Result<void>::Success();
}

} // namespace rocks
