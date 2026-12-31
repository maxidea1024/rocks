#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "SceneFrameTime.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RendererFramePacket.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 표면 물리 재질 요청(Docs/Design/MaterialSystem 21.7절)의 게임 쪽 몫이다. 렌더러는 packet이 담은
// 상태로 그리므로, 어느 인스턴스의 어느 섹션을 그릴지와 그 출력이 어느 물리 재질인지는 packet을
// 만들 때 여기서 정한다.
namespace rocks {

namespace {

platform::Atomic<uint32> nextSurfaceMaterialTraceRequest{1};

uint32 NextSurfaceMaterialTraceRequest() noexcept {
    uint32 request = 0;
    while (request == 0) {
        request = nextSurfaceMaterialTraceRequest.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }

    return request;
}

bool IsFiniteTraceVector(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// 방향을 단위 벡터로 만든다. 길이가 0이면 거짓이다. 가장 큰 성분으로 먼저 나누어 아주 짧거나 긴
// 벡터도 받는다.
bool NormalizeTraceDirection(const Vec3d& direction, Vec3d& out) noexcept {
    const double largest = math::Max(math::Abs(direction.x),
                                     math::Max(math::Abs(direction.y), math::Abs(direction.z)));
    if (!(largest > 0.0)) {
        return false;
    }

    const Vec3d scaled(direction.x / largest, direction.y / largest, direction.z / largest);
    const double length =
        math::Sqrt(scaled.x * scaled.x + scaled.y * scaled.y + scaled.z * scaled.z);
    out = Vec3d(scaled.x / length, scaled.y / length, scaled.z / length);
    return true;
}

} // namespace

// --- 장면 서브시스템 ---

Result<uint32> RenderSceneSubsystem::RequestSurfaceMaterialTrace(
    const SceneSurfaceMaterialTrace& wanted) noexcept {
    if (connection_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    SurfaceMaterialTraceEntry entry(allocator_);
    const bool isValid = !wanted.components.IsEmpty() && IsFiniteTraceVector(wanted.start) &&
                         IsFiniteTraceVector(wanted.direction) &&
                         math::IsFinite(wanted.maxDistance) && wanted.maxDistance > 0.0 &&
                         NormalizeTraceDirection(wanted.direction, entry.direction);
    if (!isValid) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = entry.components.TryAppend(wanted.components); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    entry.start = wanted.start;
    entry.maxDistance = wanted.maxDistance;
    entry.result.request = NextSurfaceMaterialTraceRequest();
    const uint32 number = entry.result.request;
    if (auto added = surfaceMaterialTraces_.Add(Move(entry)); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(number);
}

void RenderSceneSubsystem::CancelSurfaceMaterialTrace(uint32 request) noexcept {
    surfaceMaterialTraces_.Cancel(request);
}

bool RenderSceneSubsystem::TakeSurfaceMaterialTrace(SceneSurfaceMaterialTraceResult& out) noexcept {
    return surfaceMaterialTraces_.Take(out);
}

Result<void> RenderSceneSubsystem::AppendSurfaceTraceDraws(
    FrameArena& arena, ObjectHandle component, SurfaceMaterialTraceEntry& entry,
    Array<render::RenderSurfaceTraceDraw>& draws) noexcept {
    SlotHandle slot;
    (void)world_->With<MeshComponent>(
        component, [&slot](MeshComponent& mesh) noexcept { slot = mesh.RenderPrimitiveSlot(); });
    const Primitive* const owned = Find(RenderPrimitiveId{slot});
    // 장면에 없거나 올 메시가 없으면 화면에도 없다.
    if (owned == nullptr) {
        return Result<void>::Success();
    }

    const Primitive* const primitive = PacketPrimitive(*owned);
    if (primitive == nullptr) {
        return owned->stalled ? Result<void>::Success()
                              : Result<void>::Failure(ErrorCode::NotReady);
    }

    auto states = BuildSectionStates(arena, primitive->sceneMesh.Get(), primitive->mesh,
                                     EditorSectionsOf(component), render::RenderSectionHidden);
    if (!states) {
        return Result<void>::Failure(states.Error());
    }

    for (usize section = 0; section < primitive->materials.Size(); ++section) {
        const bool isHidden = section < states.Value().Size() &&
                              (states.Value()[section] & render::RenderSectionHidden) != 0;
        if (isHidden) {
            continue;
        }

        const SceneMaterialRef& material = primitive->materials[section];
        if (material.IsNull()) {
            // 머티리얼이 원래 없는 섹션에는 출력도 없다. 요청하지 못한 것이면 답을 알 수 없다.
            if (primitive->lacksMaterial) {
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            }

            continue;
        }

        auto outputs = connection_->FindPhysicalMaterialOutputs(material);
        if (!outputs) {
            return Result<void>::Failure(outputs.Error());
        }

        if (outputs.Value().IsEmpty()) {
            continue;
        }

        if (draws.Size() == render::SurfaceMaterialTraceMaxDraws) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const SurfaceMaterialTraceDraw draw{component, static_cast<uint32>(section),
                                            static_cast<uint32>(entry.physicalMaterials.Size()),
                                            static_cast<uint32>(outputs.Value().Size())};
        auto added = entry.physicalMaterials.TryAppend(outputs.Value());
        if (added) {
            added = entry.draws.TryPushBack(draw);
        }

        if (added) {
            added = draws.TryPushBack(
                render::RenderSurfaceTraceDraw{primitive->instance, draw.section});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Span<const render::RenderSurfaceTraceDraw>>
RenderSceneSubsystem::BuildSurfaceTraceDraws(FrameArena& arena,
                                             SurfaceMaterialTraceEntry& entry) noexcept {
    using Draws = Result<Span<const render::RenderSurfaceTraceDraw>>;
    // 거부된 packet에 실었던 것이 남아 있을 수 있다.
    entry.draws.Clear();
    entry.physicalMaterials.Clear();
    Array<render::RenderSurfaceTraceDraw> draws(allocator_);
    for (const ObjectHandle component : entry.components) {
        if (auto added = AppendSurfaceTraceDraws(arena, component, entry, draws); !added) {
            return Draws::Failure(added.Error());
        }
    }

    if (draws.IsEmpty()) {
        return Draws::Failure(ErrorCode::Unsupported);
    }

    auto copied = arena.TryNewArray<render::RenderSurfaceTraceDraw>(draws.Size());
    if (!copied) {
        return Draws::Failure(copied.Error());
    }

    for (usize index = 0; index < draws.Size(); ++index) {
        copied.Value()[index] = draws[index];
    }

    return Draws::Success(
        Span<const render::RenderSurfaceTraceDraw>(copied.Value().Data(), draws.Size()));
}

Result<void>
RenderSceneSubsystem::BuildSurfaceMaterialTraces(FrameArena& arena,
                                                 render::RendererFramePacket& packet) noexcept {
    // 앞 BuildFrame이 도중에 실패했으면 Commit 없이 여기로 온다.
    surfaceMaterialTraces_.Commit(false);
    const uint32 waiting = surfaceMaterialTraces_.WaitingCount();
    if (waiting == 0) {
        return Result<void>::Success();
    }

    auto requests = arena.TryNewArray<render::RenderSurfaceMaterialTraceRequest>(waiting);
    if (!requests) {
        return Result<void>::Failure(requests.Error());
    }

    const SceneFrameTime time = MakeSceneFrameTime(*world_);
    usize count = 0;
    for (SurfaceMaterialTraceEntry& entry : surfaceMaterialTraces_.Entries()) {
        if (entry.state != ReadbackRequestState::Waiting) {
            continue;
        }

        auto draws = BuildSurfaceTraceDraws(arena, entry);
        if (!draws) {
            SurfaceMaterialTraceQueue::Finish(entry, draws.Error());
            continue;
        }

        requests.Value()[count++] =
            render::RenderSurfaceMaterialTraceRequest{.request = entry.result.request,
                                                      .start = entry.start,
                                                      .direction = entry.direction,
                                                      .maxDistance = entry.maxDistance,
                                                      .draws = draws.Value(),
                                                      .time = time.time,
                                                      .realTime = time.realTime,
                                                      .deltaTime = time.deltaTime,
                                                      .realDeltaTime = time.realDeltaTime};
        SurfaceMaterialTraceQueue::Load(entry);
    }

    packet.surfaceMaterialTraces =
        Span<const render::RenderSurfaceMaterialTraceRequest>(requests.Value().Data(), count);
    return Result<void>::Success();
}

bool RenderSceneSubsystem::DeliverSurfaceMaterialTrace(uint32 request, ErrorCode error,
                                                       Span<const uint8> pixel) noexcept {
    return surfaceMaterialTraces_.Deliver(request, error, pixel);
}

// --- 연결 ---

Result<Span<const AssetId>> RenderSceneConnection::FindPhysicalMaterialOutputs(
    const SceneMaterialRef& material) const noexcept {
    using Outputs = Result<Span<const AssetId>>;
    auto info = FindLatestMaterial(material);
    if (!info) {
        return Outputs::Failure(info.Error());
    }

    const Span<const AssetId> outputs = info.Value().physicalMaterialOutputs;
    if (outputs.IsEmpty()) {
        return Outputs::Success(outputs);
    }

    // 이 머티리얼은 그려야 한다. 올라오는 mip을 기다리면 멀리 있는 물체에는 답이 끝내 없다(모든
    // mip을 요구하지 않으므로).
    if (auto drawable = CheckMaterialDrawable(info.Value(), MissingMips::Ignore); !drawable) {
        return Outputs::Failure(drawable.Error());
    }

    return Outputs::Success(outputs);
}

} // namespace rocks
