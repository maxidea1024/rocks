#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

// 런타임 가상 텍스처에 그리는 메시의 LOD를 모두 올려 목록으로 보낸다(Docs/Design/VirtualTexture
// 6.2.1절). 인스턴스의 메시는 카메라로 고른 LOD라 가상 텍스처의 페이지에는 쓸 수 없다.
namespace rocks {

namespace {

// 페이지에 그릴 LOD다. 목록이 필요 없으면 lodCount가 0이다. 고정한 LOD, Polyte 메시, LOD가 하나인
// 메시, 실행 중 만든 메시는 인스턴스의 메시로 그린다. LOD를 고정하는 CVar는 화면만 바꾼다.
InstanceLodSource LodSourceOf(const StaticMeshComponent& component, ObjectHandle version) noexcept {
    InstanceLodSource source;
    bool draws = false;
    for (const SoftObjectRef<Object>& reference : component.VirtualTextures()) {
        draws = draws || IsVirtualTextureReference(reference);
    }

    const StaticMeshLoadInfo& info = component.LoadedMeshInfo();
    if (!draws || component.RuntimeMesh() || component.ForcedLodModel() > 0 || info.hasPolyte) {
        return source;
    }

    const uint32 first = static_cast<uint32>(component.ComputeMinLod());
    if (first + 1 < info.renderLodCount) {
        source.mesh = component.GetStaticMesh().asset;
        source.version = version;
        source.firstLod = first;
        source.lodCount = math::Min(static_cast<uint32>(info.renderLodCount) - first,
                                    static_cast<uint32>(render::RenderMaxInstanceLods));
    }

    return source;
}

} // namespace

void RenderSceneSubsystem::PrepareInstanceLods(uint32 index, bool changed) noexcept {
    Primitive& primitive = primitives_[index];
    if (!changed && !primitive.instanceLodsStale &&
        (primitive.instanceLods == InstanceLodLists::None ||
         instanceLods_.IsComplete(primitive.instanceLods))) {
        return;
    }

    Result<void> prepared = Result<void>::Success();
    (void)world_->With<StaticMeshComponent>(
        primitive.component, [&](StaticMeshComponent& component) noexcept {
            // 대부분의 메시는 가상 텍스처에 그리지 않는다.
            if (component.VirtualTextures().IsEmpty() &&
                primitive.instanceLods == InstanceLodLists::None) {
                primitive.instanceLodsStale = false;
                return;
            }

            // 메시가 오면 프리미티브를 다시 만든다.
            if (!component.HasLoadedMeshInfo()) {
                return;
            }

            const AssetLease* held = MeshLeaseOf(primitive.component);
            const ObjectHandle version = held != nullptr ? held->Object() : ObjectHandle{};
            const InstanceLodSource source = LodSourceOf(component, version);
            if (auto chosen = ChooseInstanceLods(primitive, source, component); !chosen) {
                prepared = Move(chosen);
                return;
            }

            if (primitive.instanceLods != InstanceLodLists::None) {
                prepared =
                    instanceLods_.Prepare(primitive.instanceLods, *connection_, held, component);
            }
        });
    if (!prepared) {
        // 목록을 만들지 못했으면 다음 프레임에 다시 만든다. 만든 목록은 끝날 때까지 이어서 한다.
        primitive.instanceLodsStale =
            primitive.instanceLodsStale || primitive.instanceLods == InstanceLodLists::None;
        ReportLodFailure(primitive.component, prepared.Error());
    }
}

Result<void>
RenderSceneSubsystem::ChooseInstanceLods(Primitive& primitive, const InstanceLodSource& source,
                                         const StaticMeshComponent& component) noexcept {
    uint32& current = primitive.instanceLods;
    if (source.lodCount == 0) {
        instanceLods_.Release(current);
        primitive.instanceLodsStale = false;
        return Result<void>::Success();
    }

    if (!primitive.instanceLodsStale && current != InstanceLodLists::None &&
        instanceLods_.SourceOf(current) == source) {
        return Result<void>::Success();
    }

    instanceLods_.Release(current);
    // 컴포넌트가 렌더 상태를 다시 만들었을 뿐이면 앞 인스턴스의 목록을 쓴다. 그러면 그림이 같다.
    // 실패했던 머티리얼은 살아났을 수 있으므로 새로 잡는다.
    const uint32 former = primitive.predecessor != NoPrimitive
                              ? primitives_[primitive.predecessor].instanceLods
                              : InstanceLodLists::None;
    const auto isAny = [](const SceneMaterialRef&) noexcept { return true; };
    if (former != InstanceLodLists::None && instanceLods_.SourceOf(former) == source &&
        !instanceLods_.HasRecovered(former, isAny) &&
        instanceLods_.HasMaterialsOf(former, *connection_, component)) {
        current = instanceLods_.AddUser(former);
        primitive.instanceLodsStale = false;
        return Result<void>::Success();
    }

    auto created = instanceLods_.Create(source);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    current = created.Value();
    primitive.instanceLodsStale = false;
    return Result<void>::Success();
}

void RenderSceneSubsystem::NoteInstanceLodsRefreshed(Primitive& primitive,
                                                     const RenderResourceSwap& swap) noexcept {
    if (primitive.instanceLods == InstanceLodLists::None) {
        return;
    }

    const auto isRecovered = [&](const SceneMaterialRef& material) noexcept {
        const AssetId asset = LoggedMaterialAsset(material);
        for (const AssetId changed : swap.materials) {
            if (changed == asset) {
                return true;
            }
        }

        return false;
    };
    primitive.instanceLodsStale = primitive.instanceLodsStale ||
                                  instanceLods_.HasRecovered(primitive.instanceLods, isRecovered);
}

bool RenderSceneSubsystem::SendsInstanceLods(const Primitive& primitive) const noexcept {
    if (primitive.state != PrimitiveState::Live || primitive.removeInFlight ||
        (!primitive.addSent && !primitive.addInFlight)) {
        return false;
    }

    // 새 목록이 끝날 때까지는 보낸 목록으로 그린다.
    const uint32 list = primitive.instanceLods;
    if (list != InstanceLodLists::None && !instanceLods_.IsComplete(list)) {
        return false;
    }

    // 이번에 더하는 인스턴스에는 아직 목록이 없다.
    const uint32 sent = primitive.addSent ? primitive.instanceLodsSent : InstanceLodLists::None;
    if (list == InstanceLodLists::None || !instanceLods_.HasLods(list)) {
        return sent != InstanceLodLists::None && sent != list;
    }

    return list != sent && instanceLods_.IsSendable(list, *connection_);
}

Result<void> RenderSceneSubsystem::BuildInstanceLods(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    // 보낼 것이 있는 프리미티브는 지금 목록이나 앞서 보낸 목록을 쥐고 있다.
    if (connection_ == nullptr || instanceLods_.Count() == 0) {
        return Result<void>::Success();
    }

    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += SendsInstanceLods(primitive) ? 1u : 0u;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderInstanceLods>(capacity);
    if (!updates) {
        return Result<void>::Failure(updates.Error());
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        if (!SendsInstanceLods(primitive)) {
            continue;
        }

        render::RenderInstanceLods& update = updates.Value()[count++];
        update.id = primitive.instance;
        // LOD가 모두 실패한 목록은 빈 목록이 되어 앞에 보낸 것을 지운다.
        if (primitive.instanceLods != InstanceLodLists::None) {
            auto built = instanceLods_.Build(arena, primitive.instanceLods);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            update.lods = built.Value();
        }

        primitive.instanceLodsInFlight = true;
    }

    out.instanceLods = Span<const render::RenderInstanceLods>(updates.Value().Data(), count);
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitInstanceLods(Primitive& primitive, bool accepted) noexcept {
    // 렌더러가 놓은 목록이다. 자원은 다음 Prepare가 뺀다.
    if (accepted && (primitive.instanceLodsInFlight || primitive.addInFlight)) {
        instanceLods_.Release(primitive.instanceLodsSent);
    }

    if (accepted && primitive.instanceLodsInFlight) {
        primitive.instanceLodsSent = instanceLods_.AddUser(primitive.instanceLods);
    }

    primitive.instanceLodsInFlight = false;
}

void RenderSceneSubsystem::ReleaseInstanceLods(Primitive& primitive) noexcept {
    instanceLods_.Release(primitive.instanceLods);
    instanceLods_.Release(primitive.instanceLodsSent);
}

} // namespace rocks
