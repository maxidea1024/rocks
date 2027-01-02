#include "StaticMeshPortResolve.h"

#include "StaticMeshPortSettings.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/StringView.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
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
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// StaticMesh 포트의 메시 찾기다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.4절 — UE ResolveStaticMesh 3465, NiagaraSceneComponentUtils FindStaticMeshComponent 17–51·
// ResolveStaticMesh 70–103).
namespace rocks {

namespace {

bool UsesStep(PlumeStaticMeshSourceMode mode, PlumeStaticMeshSourceMode only) noexcept {
    return mode == PlumeStaticMeshSourceMode::Default || mode == only;
}

bool IsStaticMeshComponent(World& world, ObjectHandle handle) noexcept {
    if (handle.IsNull()) {
        return false;
    }

    return static_cast<bool>(
        world.With<StaticMeshComponent>(handle, [](StaticMeshComponent&) noexcept {}));
}

bool HasMeshReference(World& world, ObjectHandle component) noexcept {
    auto has = world.With<StaticMeshComponent>(component, [](StaticMeshComponent& mesh) noexcept {
        return !mesh.GetStaticMesh().IsNull();
    });
    return has && has.Value();
}

// UE FindStaticMeshComponent: StaticMeshActor root(처음 Actor만), 아니면 메시가 비지 않은 첫
// 정적 메시 컴포넌트다. withParents면 없을 때 자식 Actor의 부모 Actor에서 되풀이한다. 없으면 빈
// handle이다.
ObjectHandle FindInActor(World& world, ObjectHandle actor, bool withParents) noexcept {
    auto root = world.With<StaticMeshActor>(actor, [](StaticMeshActor& meshActor) noexcept {
        return meshActor.StaticMeshComponentHandle();
    });
    if (root && IsStaticMeshComponent(world, root.Value())) {
        return root.Value();
    }

    ObjectHandle found;
    while (found.IsNull() && !actor.IsNull()) {
        (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
            for (const ObjectHandle component : owner.Components()) {
                if (IsStaticMeshComponent(world, component) && HasMeshReference(world, component)) {
                    found = component;
                    return;
                }
            }
        });
        actor = withParents ? world.ParentActorOf(actor) : ObjectHandle{};
    }

    return found;
}

// 컴포넌트의 메시를 out에 둔다(로드 사본이 있을 때만 — 9.20.4절 메시 읽기).
Result<void> ComponentMesh(World& world, ObjectHandle component,
                           StaticMeshPortFound& out) noexcept {
    out.component = component;
    Result<void> copied = Result<void>::Success();
    (void)world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
        if (!mesh.HasLoadedMeshInfo() || mesh.GetStaticMesh().IsNull()) {
            return;
        }

        out.meshAsset = mesh.GetStaticMesh().asset;
        copied = out.meshPath.TryAssign(mesh.GetStaticMesh().objectPath.View());
    });
    return copied;
}

Result<void> SoftMesh(const SoftObjectRef<StaticMesh>& mesh, StaticMeshPortFound& out) noexcept {
    out.meshAsset = mesh.asset;
    return out.meshPath.TryAssign(mesh.objectPath.View());
}

bool Found(const StaticMeshPortFound& out) noexcept {
    return !out.component.IsNull() || !out.meshAsset.IsNull() || !out.meshObject.IsNull();
}

// User 에셋 값이 정적 메시면 그 에셋·객체다(UE ResolveStaticMesh(ObjectFrom) — Cast<UStaticMesh>).
// 에셋 매니저 Registry의 실행 문맥을 연다: World tick 안에서는 World 문맥이 열려 있어 다른
// Registry의 Borrow를 Get이 WrongContext로 거부한다(ObjectRefs.h Borrow::Get).
void UserAssetMesh(AssetManager* manager, ObjectHandle object, StaticMeshPortFound& out) noexcept {
    if (manager == nullptr || object.IsNull()) {
        return;
    }

    ObjectRegistry& registry = manager->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    if (object.registry != registry.HandleDomain()) {
        return;
    }

    const ObjectAccessScope scope(access);
    if (!registry.Resolve<StaticMesh>(access, object)) {
        return;
    }

    auto id = OutermostPackageId(registry, access, object);
    if (!id || id.Value().IsNull()) {
        return;
    }

    out.meshAsset = id.Value();
    out.meshObject = object;
}

// User 매개변수 값에서 찾는다(9.20.4절 "값에서 찾기").
Result<void> FromUserValue(const StaticMeshPortResolveInput& input,
                           StaticMeshPortFound& out) noexcept {
    const StaticMeshPortSettings& settings = *input.settings;
    if (settings.meshParameter.IsEmpty() || input.users == nullptr) {
        return Result<void>::Success();
    }

    auto index = input.users->FindIndex(settings.meshParameter.View());
    if (!index) {
        return Result<void>::Success();
    }

    const ObjectHandle object = input.users->ObjectAt(index.Value());
    if (object.IsNull()) {
        return Result<void>::Success();
    }

    if (input.users->ObjectSpaceAt(index.Value()) == PlumeObjectSpace::Asset) {
        UserAssetMesh(input.manager, object, out);
        return Result<void>::Success();
    }

    World& world = *input.world;
    if (object.registry != world.Objects().HandleDomain()) {
        return Result<void>::Success();
    }

    if (IsStaticMeshComponent(world, object)) {
        return ComponentMesh(world, object, out);
    }

    if (world.With<Actor>(object, [](Actor&) noexcept {})) {
        const ObjectHandle component = FindInActor(world, object, true);
        if (!component.IsNull()) {
            return ComponentMesh(world, component, out);
        }
    }

    return Result<void>::Success();
}

// 효과 컴포넌트부터 붙은 사슬을 올라간다(9.20.4절 "붙은 부모에서 찾기").
Result<void> FromAttachParent(World& world, ObjectHandle effectComponent,
                              StaticMeshPortFound& out) noexcept {
    ObjectHandle node = effectComponent;
    ObjectHandle top = effectComponent;
    while (!node.IsNull()) {
        if (IsStaticMeshComponent(world, node)) {
            return ComponentMesh(world, node, out);
        }

        top = node;
        auto parent = world.With<SceneComponent>(
            node, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        node = parent ? parent.Value() : ObjectHandle{};
    }

    auto rootActor = world.With<Component>(
        top, [](Component& component) noexcept { return component.GetOwner(); });
    if (!rootActor || rootActor.Value().IsNull()) {
        return Result<void>::Success();
    }

    const ObjectHandle component = FindInActor(world, rootActor.Value(), true);
    if (!component.IsNull()) {
        return ComponentMesh(world, component, out);
    }

    return Result<void>::Success();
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

} // namespace

Result<void> ResolveStaticMeshPortSource(const StaticMeshPortResolveInput& input,
                                         StaticMeshPortFound& out) noexcept {
    out.component = ObjectHandle{};
    out.meshAsset = AssetId{};
    out.meshPath.Clear();
    out.meshObject = ObjectHandle{};
    const StaticMeshPortSettings& settings = *input.settings;
    const PlumeStaticMeshSourceMode mode = settings.sourceMode;
    World* world = input.world;
    if (world != nullptr) {
        // 1·2: 원천 컴포넌트, 원천 Actor(UE try 차례 — Actor가 풀리면 3a·3b를 보지 않는다).
        bool sourceStep = false;
        if (UsesStep(mode, PlumeStaticMeshSourceMode::Source)) {
            if (IsStaticMeshComponent(*world, settings.sourceComponent)) {
                sourceStep = true;
                if (auto mesh = ComponentMesh(*world, settings.sourceComponent, out); !mesh) {
                    return mesh;
                }
            } else if (!settings.sourceActor.IsNull()) {
                auto ref = settings.sourceActor.ToRef(out.meshPath.GetAllocator());
                if (!ref) {
                    return Result<void>::Failure(ref.Error());
                }

                const ObjectHandle actor =
                    world->Resolve(ref.Value(), OwnerLevel(*world, input.effectComponent));
                if (!actor.IsNull()) {
                    sourceStep = true;
                    const ObjectHandle component = FindInActor(*world, actor, false);
                    if (!component.IsNull()) {
                        if (auto mesh = ComponentMesh(*world, component, out); !mesh) {
                            return mesh;
                        }
                    }
                }
            }
        }

        if (!sourceStep) {
            // 3a: User 매개변수 값.
            if (UsesStep(mode, PlumeStaticMeshSourceMode::MeshParameterBinding)) {
                if (auto user = FromUserValue(input, out); !user) {
                    return user;
                }
            }

            // 3b: 3a가 아무것도 찾지 못했으면 붙은 부모.
            if (!Found(out) && UsesStep(mode, PlumeStaticMeshSourceMode::AttachParent) &&
                !input.effectComponent.IsNull()) {
                if (auto parent = FromAttachParent(*world, input.effectComponent, out); !parent) {
                    return parent;
                }
            }
        }
    }

    // 4: 기본 메시(컴포넌트·메시를 모두 찾지 못했을 때만 — UE !OutComponent && !OutMesh).
    if (!Found(out) && UsesStep(mode, PlumeStaticMeshSourceMode::DefaultMeshOnly) &&
        !settings.defaultMesh.IsNull()) {
        if (auto mesh = SoftMesh(settings.defaultMesh, out); !mesh) {
            return mesh;
        }
    }

    // 5: 편집 World의 미리보기 메시(모든 모드 — UE !IsGameWorld). 편집기 데이터 빌드가 아니면
    // settings.previewMesh가 늘 비었다.
    const bool editorWorld = world != nullptr && (world->Kind() == WorldKind::Editor ||
                                                  world->Kind() == WorldKind::Preview);
    if (!Found(out) && editorWorld && !settings.previewMesh.IsNull()) {
        if (auto mesh = SoftMesh(settings.previewMesh, out); !mesh) {
            return mesh;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
