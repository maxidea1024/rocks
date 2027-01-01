#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

// 렌더러가 LOD를 고르는 메시의 LOD를 모두 올려 목록으로 보낸다. 인스턴스 묶음은 한 행에 가까운
// 인스턴스와 먼 인스턴스가 함께 있어 렌더러가 인스턴스마다 고른다(Docs/Design/Renderer 55.6절).
// 런타임 가상 텍스처에 그리는 메시는 카메라로 고른 LOD를 페이지에 쓸 수 없다(Docs/Design/
// VirtualTexture 6.2.1절).
namespace rocks {

namespace {

bool DrawsVirtualTextures(const StaticMeshComponent& component) noexcept {
    for (const SoftObjectRef<Object>& reference : component.VirtualTextures()) {
        if (IsVirtualTextureReference(reference)) {
            return true;
        }
    }

    return false;
}

// 보낼 LOD다. 목록이 필요 없으면 lodCount가 0이고 인스턴스의 메시로 그린다. LOD를 고정하는 CVar는
// 보지 않는다: 페이지의 그림은 그대로이고, 묶음은 값으로 알린다.
InstanceLodSource LodSourceOf(const StaticMeshComponent& component, bool drawsVirtualTextures,
                              bool isGroup, ObjectHandle version) noexcept {
    InstanceLodSource source;
    // 화면 크기가 없는 묶음은 고를 것이 없다.
    const bool selects = isGroup && component.LoadedMeshInfo().lodScreenSizes.Size() > 1;
    const uint32 count = component.InstanceLodCount();
    if ((drawsVirtualTextures || selects) && count != 0) {
        source.mesh = component.GetStaticMesh().asset;
        source.version = version;
        source.firstLod = static_cast<uint32>(component.ComputeMinLod());
        source.lodCount = count;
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

    const bool isGroup = primitive.kind == render::RenderInstanceKind::InstancedStaticMesh;
    Result<void> prepared = Result<void>::Success();
    (void)world_->With<StaticMeshComponent>(
        primitive.component, [&](StaticMeshComponent& component) noexcept {
            // 대부분의 메시는 가상 텍스처에 그리지 않는다.
            if (!isGroup && component.VirtualTextures().IsEmpty() &&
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
            primitive.instanceLodsWhole = DrawsVirtualTextures(component);
            const InstanceLodSource source =
                LodSourceOf(component, primitive.instanceLodsWhole, isGroup, version);
            if (auto chosen = ChooseInstanceLods(primitive, source, component); !chosen) {
                prepared = Move(chosen);
                return;
            }

            if (primitive.instanceLods != InstanceLodLists::None) {
                prepared =
                    instanceLods_.Prepare(primitive.instanceLods, *connection_, held, component);
            }
        });
    primitive.instanceLodsError = prepared ? ErrorCode::None : prepared.Error();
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
        primitive.textures.usesDirty =
            primitive.textures.usesDirty || current != InstanceLodLists::None;
        instanceLods_.Release(current);
        primitive.instanceLodsStale = false;
        return Result<void>::Success();
    }

    if (!primitive.instanceLodsStale && current != InstanceLodLists::None &&
        instanceLods_.SourceOf(current) == source) {
        return Result<void>::Success();
    }

    primitive.textures.usesDirty = true;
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

    auto created = instanceLods_.Create(source, component.LoadedMeshInfo().lodScreenSizes.View());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    current = created.Value();
    primitive.instanceLodsStale = false;
    return Result<void>::Success();
}

void RenderSceneSubsystem::NoteGroupLodSettings(const Primitive& primitive) noexcept {
    (void)world_->With<InstancedStaticMeshComponent>(
        primitive.component, [](InstancedStaticMeshComponent& component) noexcept {
            component.NoteLodSettingsChanged();
        });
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
    // 행을 물려받는 것은 교체와 같은 packet에 싣는다. 다음 packet에 실으면 그 사이 모든 인스턴스를
    // 새 메시로 그린다. 물려주는 것은 싣지 않는다.
    const bool isSwap = primitive.swapInFlight;
    if ((primitive.state != PrimitiveState::Live && !isSwap) || primitive.removeInFlight ||
        primitive.swapOutInFlight || (!primitive.addSent && !primitive.addInFlight && !isSwap)) {
        return false;
    }

    // 행에 있는 목록은 행을 물려주는 프리미티브가 안다. 이번에 더하는 인스턴스에는 아직 없다.
    const Primitive& held = isSwap ? primitives_[primitive.predecessor] : primitive;
    const uint32 sent = held.addSent ? held.instanceLodsSent : InstanceLodLists::None;
    const uint32 list = primitive.instanceLods;
    // 새 목록을 만들지 못했다. 앞에 보낸 목록을 지우지 않고, 다음 프레임에 다시 만들어 보낸다.
    if (list == InstanceLodLists::None && primitive.instanceLodsStale) {
        return false;
    }

    // 행을 곧 물려줄 묶음은 앞 목록으로 그린다. 새 목록의 첫 LOD는 행의 메시와 달라, 먼저 보내면 새
    // 메시를 준비하는 동안 모든 인스턴스를 옛 메시로 그린다.
    if (primitive.superseded && list != sent &&
        primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
        return false;
    }

    if (list != InstanceLodLists::None && !instanceLods_.IsComplete(list)) {
        // 묶음은 첫 LOD부터 준비되는 대로 보낸다. 다른 목록을 보냈으면 새 목록이 끝날 때까지 그
        // 목록으로 그린다: 이미 그리던 거친 LOD가 잠깐 사라지지 않게 한다.
        const bool replaces = sent != InstanceLodLists::None && sent != list;
        if (primitive.instanceLodsWhole || replaces || !instanceLods_.HasFirstLod(list)) {
            return false;
        }
    }

    if (list == InstanceLodLists::None || !instanceLods_.HasLods(list)) {
        return sent != InstanceLodLists::None && sent != list;
    }

    const bool isNew =
        list != sent || instanceLods_.RevisionOf(list) != held.instanceLodsRevisionSent;
    return isNew && instanceLods_.IsSendable(list, *connection_);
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
        update.id = RowOf(primitive);
        // LOD가 모두 실패한 목록은 빈 목록이 되어 앞에 보낸 것을 지운다.
        if (primitive.instanceLods != InstanceLodLists::None) {
            auto built = instanceLods_.Build(arena, primitive.instanceLods);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            update.lods = built.Value();
            primitive.instanceLodsRevisionInFlight =
                instanceLods_.RevisionOf(primitive.instanceLods);
        }

        primitive.instanceLodsInFlight = true;
    }

    out.instanceLods = Span<const render::RenderInstanceLods>(updates.Value().Data(), count);
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitInstanceLods(Primitive& primitive, bool accepted) noexcept {
    // 물려받은 행이 갖고 있는 목록은 옛 프리미티브가 보낸 것이다.
    if (accepted && primitive.swapInFlight) {
        Primitive& former = primitives_[primitive.predecessor];
        primitive.instanceLodsSent = former.instanceLodsSent;
        primitive.instanceLodsRevisionSent = former.instanceLodsRevisionSent;
        former.instanceLodsSent = InstanceLodLists::None;
        primitive.textures.usesDirty =
            primitive.textures.usesDirty || primitive.instanceLodsSent != primitive.instanceLods;
    }

    // 렌더러가 놓은 목록이다. 자원은 다음 Prepare가 뺀다.
    if (accepted && (primitive.instanceLodsInFlight || primitive.addInFlight)) {
        // 다른 목록을 그리던 동안 적은 텍스처를 뺀다.
        primitive.textures.usesDirty =
            primitive.textures.usesDirty || (primitive.instanceLodsSent != InstanceLodLists::None &&
                                             primitive.instanceLodsSent != primitive.instanceLods);
        instanceLods_.Release(primitive.instanceLodsSent);
    }

    if (accepted && primitive.instanceLodsInFlight) {
        primitive.instanceLodsSent = instanceLods_.AddUser(primitive.instanceLods);
        primitive.instanceLodsRevisionSent = primitive.instanceLodsRevisionInFlight;
    }

    primitive.instanceLodsInFlight = false;
}

void RenderSceneSubsystem::ReleaseInstanceLods(Primitive& primitive) noexcept {
    instanceLods_.Release(primitive.instanceLods);
    instanceLods_.Release(primitive.instanceLodsSent);
}

} // namespace rocks
