#include "PlumeMeshEntriesUpdate.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <Plume/PlumeMeshResolve.h>
#include <Plume/PlumeMeshResolveInput.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

namespace {

// 두 User 객체 값이 같은가(handle·공간 어긋남·저장 값).
bool MeshSameUserValue(const PlumeUserObjectValue& left,
                       const PlumeUserObjectValue& right) noexcept {
    return left.handle == right.handle && left.wrongSpace == right.wrongSpace &&
           left.stored == right.stored;
}

// 다시 풀어야 하는가(아직 풀지 않음과 10.21.5절 조건 넷 — 빠진 원소는 풀린 수 < 원소 수).
bool MeshNeedsResolve(const PlumeRuntimeMeshRenderer& renderer,
                      const PlumeMeshRenderInfoLookup& lookup,
                      const PlumeMeshRendererState& mesh) noexcept {
    if (!mesh.resolved || mesh.entries.Size() != renderer.settings.meshes.Size()) {
        return true;
    }

    if (mesh.resolvedUserIndices.Size() != mesh.userIndices.Size() ||
        mesh.resolvedUserValues.Size() != mesh.userValues.Size()) {
        return true;
    }

    for (usize index = 0; index < mesh.userIndices.Size(); ++index) {
        if (mesh.userIndices[index] != mesh.resolvedUserIndices[index] ||
            !MeshSameUserValue(mesh.userValues[index], mesh.resolvedUserValues[index])) {
            return true;
        }
    }

    for (const PlumeMeshEntry& entry : mesh.entries) {
        if (!lookup.IsLiveMesh(entry.mesh)) {
            return true;
        }
    }

    return false;
}

// 경고 이름 "<시스템>.<이미터>"다. 오류: OutOfMemory.
Result<void> MeshLabel(const PlumeSystemRuntimeData& data, uint32 emitter, String& label) noexcept {
    label.Clear();
    if (auto assigned = label.TryAssign(data.name.View()); !assigned) {
        return assigned;
    }

    if (emitter >= data.compiled.emitters.Size()) {
        return Result<void>::Success();
    }

    if (auto dot = label.TryAppend("."); !dot) {
        return dot;
    }

    return label.TryAppend(data.compiled.emitters[emitter].name.View());
}

} // namespace

Result<void> PlumeUpdateMeshEntries(const PlumeSystemRuntimeData& data,
                                    const PlumeSystemInstance& instance,
                                    const PlumeMeshRenderInfoLookup& lookup,
                                    PlumeMeshWarnedSet* warned,
                                    Span<PlumeRendererState> states) noexcept {
    for (PlumeRendererState& state : states) {
        if (state.kind != PlumeRendererKind::Mesh) {
            continue;
        }

        const PlumeRuntimeMeshRenderer& renderer = data.meshRenderers[state.index];
        PlumeMeshRendererState& mesh = state.mesh;
        if (!MeshNeedsResolve(renderer, lookup, mesh)) {
            continue;
        }

        // 풀이가 실패하거나 중간에 끊겨도 entries는 바뀌었으므로 다음 보내기에서 보낸 목록으로
        // 옮긴다(받아들여진 묶음과 보낸 목록이 어긋나지 않게).
        mesh.resolved = false;
        mesh.entriesUnsent = true;
        String label(mesh.entries.GetAllocator());
        if (auto named = MeshLabel(data, renderer.emitter, label); !named) {
            return named;
        }

        PlumeMeshResolveInput input;
        input.settings = &renderer.settings;
        input.userObjects = &renderer.userObjects;
        input.users = &instance.Users();
        input.userIndices = mesh.userIndices.View();
        input.lookup = &lookup;
        input.label = label.View();
        input.warned = warned;
        if (auto resolved = PlumeResolveMeshEntries(input, mesh.entries); !resolved) {
            return resolved;
        }

        mesh.resolvedUserIndices.Clear();
        mesh.resolvedUserValues.Clear();
        if (auto copied = mesh.resolvedUserIndices.TryAppend(mesh.userIndices); !copied) {
            return copied;
        }

        if (auto copied = mesh.resolvedUserValues.TryAppend(mesh.userValues); !copied) {
            return copied;
        }

        mesh.resolved = true;
        mesh.entriesUnsent = true;
    }

    return Result<void>::Success();
}

Result<void> PlumeCopyMeshEntries(const Array<PlumeMeshEntry>& source,
                                  Array<PlumeMeshEntry>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeMeshEntry& from : source) {
        PlumeMeshEntry entry(out.GetAllocator());
        entry.sourceIndex = from.sourceIndex;
        entry.mesh = from.mesh;
        entry.lodSelection = from.lodSelection;
        entry.firstLod = from.firstLod;
        entry.lodCount = from.lodCount;
        entry.perParticleOpenEnds = from.perParticleOpenEnds;
        entry.lodDistanceFactor = from.lodDistanceFactor;
        entry.scale = from.scale;
        entry.rotation = from.rotation;
        entry.pivotOffset = from.pivotOffset;
        entry.pivotOffsetSpace = from.pivotOffsetSpace;
        Result<void> copied = entry.screenSizes.TryAppend(from.screenSizes);
        if (copied) {
            copied = entry.materials.TryAppend(from.materials);
        }

        if (!copied) {
            out.Clear();
            return copied;
        }

        (void)out.TryPushBack(Move(entry));
    }

    return Result<void>::Success();
}

} // namespace rocks
