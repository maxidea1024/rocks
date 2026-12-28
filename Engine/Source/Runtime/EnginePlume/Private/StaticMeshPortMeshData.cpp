#include "StaticMeshPortMeshData.h"

#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "StaticMeshPortCpuAccess.h"
#include "StaticMeshPortInstanceData.h"
#include "StaticMeshPortMeshFill.h"
#include "StaticMeshPortSocketText.h"
#include "StaticMeshPortRuntime.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>

// StaticMesh 포트의 메시 열기다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.4절 상주·LOD·메시 검사, 9.20.5절 초기화 4–7 — UE Init 820–1094).
namespace rocks {

namespace {

// LOD k부터 정점이 있는 첫 LOD다(UE GetFirstValidLODIdx). 없으면 −1이다.
int32 FirstValidLod(const StaticMesh& mesh, int32 first) noexcept {
    const int32 count = static_cast<int32>(mesh.renderData.lods.Size());
    for (int32 lod = first < 0 ? 0 : first; lod < count; ++lod) {
        if (mesh.renderData.lods[static_cast<usize>(lod)].vertexCount > 0) {
            return lod;
        }
    }

    return -1;
}

// 포트 근원 이름이다(경고 글 — UE DI GetFullName 자리).
StringView PortLabel(const PlumePortInstanceContext& context) noexcept {
    if (context.compiled == nullptr || context.source >= context.compiled->portSources.Size()) {
        return StringView();
    }

    return context.compiled->portSources[context.source].name.View();
}

} // namespace

int32 StaticMeshPortSelectLod(const StaticMesh& mesh, int32 requested, bool allowStreamingLods,
                              int32& minLod) noexcept {
    const int32 count = static_cast<int32>(mesh.renderData.lods.Size());
    minLod = 0;
    if (count <= 0) {
        return -1;
    }

    const int32 inlined = static_cast<int32>(StaticMeshInlinedLodCount(mesh.renderData));
    const int32 firstReadable = count - inlined;
    int32 lower = math::Clamp(mesh.minLod.defaultValue, 0, count - 1);
    const int32 inlineOnly = engine_plume_variables::StaticMeshUseInlineLodsOnlyVar.GetOrDefault();
    if (inlineOnly == 1 || (inlineOnly == 2 && !allowStreamingLods)) {
        // UE는 대입(m = N − I)이라 최소 LOD 아래를 고를 수 있다(고침, PUD349).
        lower = lower > firstReadable ? lower : firstReadable;
    }

    minLod = lower;
    const int32 request = requested < 0 ? count + requested : requested;
    const int32 low = FirstValidLod(mesh, firstReadable > lower ? firstReadable : lower);
    // UE FMath::Clamp(r, lo, N − 1): r < lo면 lo, 아니면 min(r, N − 1).
    const int32 lod = request < low ? low : (request < count - 1 ? request : count - 1);
    return lod >= 0 && lod < count ? lod : -1;
}

ObjectHandle StaticMeshPortMeshObject(const AssetManager& manager,
                                      const StaticMeshPortInstanceData& state) noexcept {
    if (!state.meshObject.IsNull()) {
        return state.meshObject;
    }

    if (state.meshPath.IsEmpty()) {
        return state.lease.IsValid() ? state.lease.Object() : ObjectHandle{};
    }

    auto found = manager.FindLoadedObject(state.meshAsset, state.meshPath.View());
    return found ? found.Value() : ObjectHandle{};
}

Result<void>
StaticMeshPortRuntime::OpenMesh(StaticMeshPortInstanceData& state,
                                const PlumePortInstanceContext& context) const noexcept {
    AssetManager& manager = *state.manager;
    auto lease = manager.AcquireResidentLease(state.meshAsset);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotReady) {
            // 상주하지 않음(효과 컴포넌트 override·미리보기 메시): 로드를 기다린다(경고 없음).
            RequestLoad(state);
        } else {
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System} could not load mesh {Mesh} "
                         "({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(lease.Error()));
        }

        return Result<void>::Success();
    }

    state.lease = Move(lease.Value());
    const ObjectHandle target = StaticMeshPortMeshObject(manager, state);
    const int32 requested = RequestedLod(state);
    const StaticMeshPortSocketText text{PortLabel(context), state.meshAsset, state.sourceComponent};
    Result<void> filled = Result<void>::Success();
    // 메시 객체를 열지 못한 오류다(경로의 객체 없음 NotFound·Resolve·바깥 패키지 — 9.20.5절 "열기
    // 실패"). LOD 범위 밖 등 정해진 결과는 여기에 두지 않는다.
    Result<void> objectOpened = Result<void>::Success();
    auto opened = manager.With(state.lease, [&](ObjectHandle representative) noexcept {
        (void)representative;
        if (target.IsNull()) {
            objectOpened = Result<void>::Failure(ErrorCode::NotFound);
            return;
        }

        ObjectRegistry& registry = manager.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrowed = registry.Resolve<StaticMesh>(access, target);
        if (!borrowed) {
            objectOpened = Result<void>::Failure(borrowed.Error());
            return;
        }

        auto mesh = borrowed.Value().Get();
        if (!mesh) {
            objectOpened = Result<void>::Failure(mesh.Error());
            return;
        }

        const StaticMesh& value = *mesh.Value();
        // 검사 2: Polyte 데이터가 있는데 대체 렌더 LOD가 없다(UE Nanite fallback 없음).
        if (value.polyte.IsPresent() && value.renderData.lods.IsEmpty()) {
            Log::Warning(LogEnginePlume,
                         "Plume StaticMeshPort mesh has no fallback render LODs. Enable the Polyte "
                         "fallback mesh to fix this issue. System: {System}, Mesh: {Mesh}",
                         context.instance->SystemName(), state.meshAsset);
            return;
        }

        // 검사 3: LOD 고르기.
        const int32 lod = StaticMeshPortSelectLod(
            value, requested, settings_.allowSamplingFromStreamingLods, state.minLod);
        if (lod < 0) {
            return;
        }

        // 검사 4: 정점 창.
        auto outermost = registry.GetOutermost(access, target);
        if (!outermost) {
            objectOpened = Result<void>::Failure(outermost.Error());
            return;
        }

        auto package = registry.Resolve<Package>(access, outermost.Value());
        if (!package) {
            objectOpened = Result<void>::Failure(package.Error());
            return;
        }

        auto packageValue = package.Value().Get();
        if (!packageValue) {
            objectOpened = Result<void>::Failure(packageValue.Error());
            return;
        }

        auto vertices =
            StaticMeshLodVertices::Open(value, *packageValue.Value(), static_cast<uint32>(lod));
        if (vertices) {
            state.lod.Emplace(vertices.Value());
        } else if (vertices.Error() == ErrorCode::Unsupported) {
            if (StaticMeshPortCallsNeedCpuAccess(context.compiled, context.source)) {
                Log::Info(LogEnginePlume,
                          "StaticMesh port used by CPU emitter and does not allow CPU access. "
                          "System: {System}, Mesh: {Mesh}",
                          context.instance->SystemName(), state.meshAsset);
                return;
            }
        } else {
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System} could not read mesh {Mesh} "
                         "LOD {Lod} ({Error})",
                         context.instance->SystemName(), state.meshAsset, lod,
                         ErrorCodeName(vertices.Error()));
            return;
        }

        state.lodIndex = lod;
        state.lodCount = static_cast<int32>(value.renderData.lods.Size());
        state.meshValid = true;
        const StaticMeshRenderLod& renderLod = value.renderData.lods[static_cast<usize>(lod)];
        state.renderLod = &renderLod;
        filled = StaticMeshPortFillSections(state, renderLod, settings_.allowedMaterialSlots.View(),
                                            *allocator_);
        if (filled) {
            filled = StaticMeshPortFillSockets(state, value, registry.Names(),
                                               settings_.filteredSockets.View(), text);
        }

        StaticMeshPortFillBounds(state, value);
    });
    if (!opened || !objectOpened) {
        Log::Warning(LogEnginePlume,
                     "Plume port StaticMeshPort of system {System} could not open mesh {Mesh} "
                     "({Error})",
                     context.instance->SystemName(), state.meshAsset,
                     ErrorCodeName(!opened ? opened.Error() : objectOpened.Error()));
        state.lod.Reset();
        state.renderLod = nullptr;
        state.lodIndex = -1;
        return Result<void>::Success();
    }

    if (!state.meshValid) {
        state.lod.Reset();
        state.renderLod = nullptr;
        state.lodIndex = -1;
    }

    return filled;
}

} // namespace rocks
