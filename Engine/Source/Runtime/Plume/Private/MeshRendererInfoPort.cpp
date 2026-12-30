#include "PlumeAllocator.h"
#include "PlumeLog.h"
#include "PlumeMeshRendererInfoRuntime.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Plume/MeshRendererInfoPort.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshBoundsLookup.h>

// mesh 렌더러 정보 포트다(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md
// 9.14.1·9.14.3절).
namespace rocks {

namespace {

constexpr uint32 MeshPortAxes = 3;

// 경계를 얻지 못한 메시를 경고한다. warned가 있으면 메시마다 한 번이다(9.14.3절 — 렌더러 경계
// 경고와 목록을 함께 쓰지 않는다). 오류: 목록에 더하다 할당 실패.
Result<void> WarnMissingMesh(const PlumePortRuntimeSource& source, ObjectHandle mesh,
                             PlumeMeshBoundsStatus status) noexcept {
    if (source.warnedMeshes != nullptr) {
        for (const ObjectHandle warned : *source.warnedMeshes) {
            if (warned == mesh) {
                return Result<void>::Success();
            }
        }

        if (auto pushed = source.warnedMeshes->TryPushBack(mesh); !pushed) {
            return pushed;
        }
    }

    if (status == PlumeMeshBoundsStatus::NoRenderData) {
        Log::Warning(LogPlume,
                     "Plume mesh renderer info port {Port} mesh {Slot}:{Generation} has no render "
                     "data; the port reads zero bounds",
                     source.label, mesh.slot, mesh.generation);
    } else {
        Log::Warning(LogPlume,
                     "Plume mesh renderer info port {Port} mesh {Slot}:{Generation} was not found; "
                     "the port reads zero bounds",
                     source.label, mesh.slot, mesh.generation);
    }

    return Result<void>::Success();
}

// 원소 하나의 경계다(확장 경계 × scale — double 곱 뒤 float, 음수 scale의 뒤집힌 min·max는
// 그대로 — UE, PUD304).
PlumeMeshRendererInfoBounds ScaledBounds(const Box<double>& box, const Vec3d& scale) noexcept {
    const double low[MeshPortAxes] = {box.min.x * scale.x, box.min.y * scale.y,
                                      box.min.z * scale.z};
    const double high[MeshPortAxes] = {box.max.x * scale.x, box.max.y * scale.y,
                                       box.max.z * scale.z};
    PlumeMeshRendererInfoBounds bounds;
    for (uint32 axis = 0; axis < MeshPortAxes; ++axis) {
        bounds.min[axis] = static_cast<float>(low[axis]);
        bounds.max[axis] = static_cast<float>(high[axis]);
    }

    return bounds;
}

// 렌더러 메시 원소마다 경계를 모은다(9.14.3절).
Result<void> CollectBounds(const PlumePortRuntimeSource& source,
                           const PlumeMeshRendererProperties& renderer,
                           Array<PlumeMeshRendererInfoBounds>& out) noexcept {
    if (auto reserved = out.TryReserve(renderer.meshes.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < renderer.meshes.Size(); ++index) {
        const PlumeMeshRendererMesh& entry = renderer.meshes[index];
        PlumeMeshRendererInfoBounds bounds;
        if (!entry.mesh.Handle().IsNull()) {
            if (source.meshBounds == nullptr) {
                Log::Error(LogPlume,
                           "Plume mesh renderer info port {Port} has meshes but no mesh bounds "
                           "lookup",
                           source.label);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const PlumeMeshBoundsResult found = source.meshBounds->Find(entry.mesh);
            if (found.status == PlumeMeshBoundsStatus::Failed) {
                Log::Error(LogPlume,
                           "Plume mesh renderer info port {Port} mesh bounds lookup failed "
                           "({Error})",
                           source.label, ErrorCodeName(found.error));
                return Result<void>::Failure(found.error);
            }

            // 찾았어도 상자가 무효(빈 메시 — 어느 축이든 min > max)면 0 상자다(UE
            // UpdateCachedData는 LocalBounds.IsValid가 거짓이면 0으로 둔다 — 경고 없음).
            if (found.status == PlumeMeshBoundsStatus::Found) {
                if (found.box.IsValid()) {
                    bounds = ScaledBounds(found.box, entry.scale);
                }
            } else if (auto warned = WarnMissingMesh(source, entry.mesh.Handle(), found.status);
                       !warned) {
                return warned;
            }
        }

        (void)out.TryPushBack(bounds);
    }

    return Result<void>::Success();
}

} // namespace

MeshRendererInfoPort::MeshRendererInfoPort(Allocator& allocator) noexcept
    : RendererInfoPortBase(allocator) {
}

bool MeshRendererInfoPort::Equals(const PlumeDataPort& other) const noexcept {
    return static_cast<const MeshRendererInfoPort&>(other).meshRenderer.Handle() ==
           meshRenderer.Handle();
}

Result<void> MeshRendererInfoPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                  PlumeDataPort& destination) const noexcept {
    const ObjectHandle renderer = meshRenderer.Handle();
    // 원본 Registry를 모르면 참조를 옮길 수 없다(PlumeCopyPort가 채운다 — 직접 부른 쪽이 비우면
    // 조용히 같은 Registry로 보지 않는다).
    if (!renderer.IsNull() && target.sourceRegistry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!renderer.IsNull() && target.sourceRegistry != &target.registry) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto& out = static_cast<MeshRendererInfoPort&>(destination);
    return target.registry.SetReference(target.access, target.destination, out.meshRenderer,
                                        renderer);
}

Result<UniquePtr<PlumePortRuntime>>
MeshRendererInfoPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Array<PlumeMeshRendererInfoBounds> bounds(detail::PlumeAllocator());
    // 빈 참조면 렌더러 기본값이다(UE GetDefault — 메시 0개, SubUV (1, 1)·blend 참).
    bool subImageBlend = true;
    float subImageSize[2] = {1.0f, 1.0f};
    const ObjectHandle renderer = meshRenderer.Handle();
    if (!renderer.IsNull()) {
        if (source.registry == nullptr || source.access == nullptr) {
            return RuntimeResult::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed =
            source.registry->Resolve<PlumeMeshRendererProperties>(*source.access, renderer);
        if (!borrowed) {
            return RuntimeResult::Failure(borrowed.Error());
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            return RuntimeResult::Failure(read.Error());
        }

        const PlumeMeshRendererProperties& mesh = *read.Value();
        if (auto collected = CollectBounds(source, mesh, bounds); !collected) {
            return RuntimeResult::Failure(collected.Error());
        }

        subImageBlend = mesh.subImageBlend;
        subImageSize[0] = static_cast<float>(mesh.subImageSize.x);
        subImageSize[1] = static_cast<float>(mesh.subImageSize.y);
    }

    auto made = UniquePtr<PlumeMeshRendererInfoRuntime>::TryMake(
        detail::PlumeAllocator(), Move(bounds), subImageBlend, subImageSize);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

ObjectHandle MeshRendererInfoPort::RendererHandle() const noexcept {
    return meshRenderer.Handle();
}

} // namespace rocks
