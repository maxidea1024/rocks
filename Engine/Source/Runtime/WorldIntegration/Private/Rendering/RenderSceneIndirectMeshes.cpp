#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "../RenderLodSettings.h"

// 간접 조명이 물체의 표면을 읽을 때 그릴 LOD를 따로 올려 보낸다(Docs/Design/EngineRuntime 30.9.7절
// ML5d). 그리는 LOD가 카메라를 따라 바뀌어도 Radia의 카드와 voxel을 다시 만들지 않는다.
namespace rocks {

namespace {

// 읽는 view가 없어진 뒤 이만큼의 Prepare 동안 쥐고 있는다. 잠깐 끊긴 view가 다시 올리지 않게 한다.
constexpr uint32 IndirectMeshKeepFrames = 120;

// 간접 조명이 쓸 LOD 하나다. 따로 보낼 것이 없으면 lodCount가 0이고 그리는 메시를 쓴다. LOD를
// 고정하는 CVar는 화면만 바꾼다.
VirtualTextureLodSource IndirectSourceOf(const StaticMeshComponent& component, ObjectHandle version,
                                         float targetScreenSize) noexcept {
    VirtualTextureLodSource source;
    const StaticMeshLoadInfo& info = component.LoadedMeshInfo();
    if (component.RuntimeMesh() || component.ForcedLodModel() > 0 || info.hasPolyte) {
        return source;
    }

    const uint32 first = static_cast<uint32>(component.ComputeMinLod());
    if (first + 1 < info.renderLodCount) {
        source.mesh = component.GetStaticMesh().asset;
        source.version = version;
        source.firstLod = SelectIndirectMeshLod(info.lodScreenSizes.View(), first,
                                                info.renderLodCount, targetScreenSize);
        source.lodCount = 1;
    }

    return source;
}

} // namespace

void RenderSceneSubsystem::UpdateIndirectMeshNeed() noexcept {
    bool isRead = false;
    for (const MeshLodView& view : lodViews_) {
        isRead = isRead || view.readsIndirectMeshes;
    }

    const bool wasNeeded = indirectMeshesNeeded_;
    if (isRead) {
        indirectMeshesNeeded_ = true;
        indirectIdleFrames_ = 0;
    } else if (indirectMeshesNeeded_) {
        ++indirectIdleFrames_;
        indirectMeshesNeeded_ = indirectIdleFrames_ < IndirectMeshKeepFrames;
    }

    const float target = render_lod_settings::IndirectMeshTargetScreenSize();
    indirectMeshesChanged_ =
        wasNeeded != indirectMeshesNeeded_ || target != indirectTargetScreenSize_;
    indirectTargetScreenSize_ = target;
}

void RenderSceneSubsystem::PrepareIndirectMesh(uint32 index, bool changed) noexcept {
    Primitive& primitive = primitives_[index];
    if (!changed && !indirectMeshesChanged_ && !primitive.indirectMeshStale &&
        (primitive.indirectMesh == VirtualTextureLodLists::None ||
         indirectMeshes_.IsComplete(primitive.indirectMesh))) {
        return;
    }

    if (!indirectMeshesNeeded_) {
        indirectMeshes_.Release(primitive.indirectMesh);
        primitive.indirectMeshStale = false;
        return;
    }

    Result<void> prepared = Result<void>::Success();
    (void)world_->With<StaticMeshComponent>(
        primitive.component, [&](StaticMeshComponent& component) noexcept {
            // 메시가 오면 프리미티브를 다시 만든다.
            if (!component.HasLoadedMeshInfo()) {
                return;
            }

            const AssetLease* held = MeshLeaseOf(primitive.component);
            const ObjectHandle version = held != nullptr ? held->Object() : ObjectHandle{};
            const VirtualTextureLodSource source =
                IndirectSourceOf(component, version, indirectTargetScreenSize_);
            if (auto chosen = ChooseIndirectMesh(primitive, source, component); !chosen) {
                prepared = Move(chosen);
                return;
            }

            if (primitive.indirectMesh != VirtualTextureLodLists::None) {
                prepared =
                    indirectMeshes_.Prepare(primitive.indirectMesh, *connection_, held, component);
            }
        });
    if (!prepared) {
        // 만들지 못했으면 다음 프레임에 다시 만든다. 만든 것은 끝날 때까지 이어서 한다.
        primitive.indirectMeshStale =
            primitive.indirectMeshStale || primitive.indirectMesh == VirtualTextureLodLists::None;
        ReportLodFailure(primitive.component, prepared.Error());
    }
}

Result<void>
RenderSceneSubsystem::ChooseIndirectMesh(Primitive& primitive,
                                         const VirtualTextureLodSource& source,
                                         const StaticMeshComponent& component) noexcept {
    uint32& current = primitive.indirectMesh;
    if (source.lodCount == 0) {
        indirectMeshes_.Release(current);
        primitive.indirectMeshStale = false;
        return Result<void>::Success();
    }

    if (!primitive.indirectMeshStale && current != VirtualTextureLodLists::None &&
        indirectMeshes_.SourceOf(current) == source) {
        return Result<void>::Success();
    }

    indirectMeshes_.Release(current);
    // 컴포넌트가 렌더 상태를 다시 만들었을 뿐이면 앞 인스턴스의 것을 쓴다. 실패했던 머티리얼은
    // 살아났을 수 있으므로 새로 잡는다.
    const uint32 former = primitive.predecessor != NoPrimitive
                              ? primitives_[primitive.predecessor].indirectMesh
                              : VirtualTextureLodLists::None;
    const auto isAny = [](const SceneMaterialRef&) noexcept { return true; };
    if (former != VirtualTextureLodLists::None && indirectMeshes_.SourceOf(former) == source &&
        !indirectMeshes_.HasRecovered(former, isAny) &&
        indirectMeshes_.HasMaterialsOf(former, *connection_, component)) {
        current = indirectMeshes_.AddUser(former);
        primitive.indirectMeshStale = false;
        return Result<void>::Success();
    }

    auto created = indirectMeshes_.Create(source);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    current = created.Value();
    primitive.indirectMeshStale = false;
    return Result<void>::Success();
}

void RenderSceneSubsystem::NoteIndirectMeshRefreshed(Primitive& primitive,
                                                     const RenderResourceSwap& swap) noexcept {
    if (primitive.indirectMesh == VirtualTextureLodLists::None) {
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
    primitive.indirectMeshStale = primitive.indirectMeshStale ||
                                  indirectMeshes_.HasRecovered(primitive.indirectMesh, isRecovered);
}

bool RenderSceneSubsystem::SendsIndirectMesh(const Primitive& primitive) const noexcept {
    if (primitive.state != PrimitiveState::Live || primitive.removeInFlight ||
        (!primitive.addSent && !primitive.addInFlight)) {
        return false;
    }

    // 메모리가 모자라 새것을 만들지 못했다. 만들 때까지 앞에 보낸 것을 지우지 않는다.
    if (primitive.indirectMeshStale) {
        return false;
    }

    // 새것이 끝날 때까지는 보낸 것으로 찍는다.
    const uint32 mesh = primitive.indirectMesh;
    if (mesh != VirtualTextureLodLists::None && !indirectMeshes_.IsComplete(mesh)) {
        return false;
    }

    // 이번에 더하는 인스턴스에는 아직 없다.
    const uint32 sent =
        primitive.addSent ? primitive.indirectMeshSent : VirtualTextureLodLists::None;
    if (mesh == VirtualTextureLodLists::None || !indirectMeshes_.HasLods(mesh)) {
        return sent != VirtualTextureLodLists::None && sent != mesh;
    }

    return (mesh != sent || IndirectSectionsOf(primitive) != primitive.indirectSectionsSent) &&
           indirectMeshes_.IsSendable(mesh, *connection_);
}

uint64 RenderSceneSubsystem::IndirectSectionsOf(const Primitive& primitive) const noexcept {
    const EditorSections* const sections = EditorSectionsOf(primitive.component);
    return sections != nullptr ? sections->HiddenRevisionFor(
                                     indirectMeshes_.SourceOf(primitive.indirectMesh).firstLod)
                               : 0;
}

void RenderSceneSubsystem::NoteIndirectTextures(Primitive& primitive) noexcept {
    const uint64 mesh = indirectMeshes_.RevisionOf(primitive.indirectMesh);
    const uint64 sent = primitive.indirectMeshSent != primitive.indirectMesh
                            ? indirectMeshes_.RevisionOf(primitive.indirectMeshSent)
                            : 0;
    primitive.textures.usesDirty = primitive.textures.usesDirty ||
                                   mesh != primitive.texturesIndirect ||
                                   sent != primitive.texturesIndirectSent;
    primitive.texturesIndirect = mesh;
    primitive.texturesIndirectSent = sent;
}

Result<void> RenderSceneSubsystem::BuildIndirectMeshes(FrameArena& arena,
                                                       render::SceneChangeList& out) noexcept {
    // 보낼 것이 있는 프리미티브는 지금 것이나 앞서 보낸 것을 쥐고 있다.
    if (connection_ == nullptr || indirectMeshes_.Count() == 0) {
        return Result<void>::Success();
    }

    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += SendsIndirectMesh(primitive) ? 1u : 0u;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderInstanceIndirectMesh>(capacity);
    if (!updates) {
        return Result<void>::Failure(updates.Error());
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        if (!SendsIndirectMesh(primitive)) {
            continue;
        }

        render::RenderInstanceIndirectMesh& update = updates.Value()[count++];
        update.id = primitive.instance;
        primitive.indirectMeshInFlight = true;
        primitive.indirectSectionsInFlight = 0;
        // 보낼 것이 없거나 LOD가 실패했으면 null이 되어 앞에 보낸 것을 지운다.
        if (primitive.indirectMesh == VirtualTextureLodLists::None ||
            !indirectMeshes_.HasLods(primitive.indirectMesh)) {
            continue;
        }

        const VirtualTextureLodSource& source = indirectMeshes_.SourceOf(primitive.indirectMesh);
        const RenderMeshKey key{source.mesh, source.firstLod, RenderMeshKind::Static,
                                source.version};
        const EditorSections* const sections = EditorSectionsOf(primitive.component);
        auto built = indirectMeshes_.Build(arena, primitive.indirectMesh);
        // 강조는 화면의 것이다. 숨긴 섹션만 카드에서 뺀다.
        auto states =
            BuildSectionStates(arena, nullptr, key, sections, render::RenderSectionHidden);
        if (!built || !states) {
            return Result<void>::Failure(!built ? built.Error() : states.Error());
        }

        update.mesh = built.Value()[0].mesh;
        update.sectionMaterials = built.Value()[0].sectionMaterials;
        update.sectionStates = states.Value();
        primitive.indirectSectionsInFlight = IndirectSectionsOf(primitive);
    }

    out.indirectMeshes =
        Span<const render::RenderInstanceIndirectMesh>(updates.Value().Data(), count);
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitIndirectMesh(Primitive& primitive, bool accepted) noexcept {
    // 렌더러가 놓은 것이다. 자원은 다음 Prepare가 뺀다.
    if (accepted && (primitive.indirectMeshInFlight || primitive.addInFlight)) {
        indirectMeshes_.Release(primitive.indirectMeshSent);
    }

    if (accepted && primitive.indirectMeshInFlight) {
        primitive.indirectMeshSent = indirectMeshes_.AddUser(primitive.indirectMesh);
        primitive.indirectSectionsSent = primitive.indirectSectionsInFlight;
    }

    primitive.indirectMeshInFlight = false;
}

void RenderSceneSubsystem::ReleaseIndirectMesh(Primitive& primitive) noexcept {
    indirectMeshes_.Release(primitive.indirectMesh);
    indirectMeshes_.Release(primitive.indirectMeshSent);
}

} // namespace rocks
