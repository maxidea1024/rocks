#include "RenderTraceLog.h"
#include "RenderTraceSettings.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <RenderTrace/RenderTraceSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::RenderTraceSubsystem)

namespace rocks {

namespace {

// 로드돼 있는 물리 재질의 표면 종류를 읽는다. 머티리얼이 물리 재질을 Hard로 참조하므로 그
// 머티리얼을 쓰는 메시가 있는 동안에는 로드돼 있다. 오류: 에셋 manager가 없거나 로드돼 있지 않으면
// NotReady, 그 밖은 ReadPhysicalBodyMaterial의 오류.
Result<uint8> ReadTracedSurfaceType(const World& world, AssetId physicalMaterial) noexcept {
    using Surface = Result<uint8>;
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* const manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr) {
        return Surface::Failure(ErrorCode::NotReady);
    }

    auto lease = manager->AcquireResidentLease(physicalMaterial);
    if (!lease) {
        return Surface::Failure(lease.Error());
    }

    BodyMaterial value;
    ErrorCode error = ErrorCode::None;
    auto opened = manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        auto read = ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), object, value);
        error = read ? ErrorCode::None : read.Error();
    });
    if (!opened) {
        return Surface::Failure(opened.Error());
    }

    return error == ErrorCode::None ? Surface::Success(value.surfaceType) : Surface::Failure(error);
}

} // namespace

RenderTraceSubsystem::RenderTraceSubsystem(Allocator& allocator) noexcept : pending_(allocator) {
}

RenderTraceSubsystem::~RenderTraceSubsystem() noexcept = default;

WorldSubsystemType RenderTraceSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<RenderTraceSubsystem>();
    type.name = "RenderTrace";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<RenderTraceSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

bool RenderTraceSubsystem::IsEnabled() noexcept {
    return ReadRenderTraceEnabled();
}

Result<uint32> RenderTraceSubsystem::TraceComponents(const SceneSurfaceMaterialTrace& wanted,
                                                     RenderTraceDelegate onDone) noexcept {
    using Request = Result<uint32>;
    if (!IsEnabled()) {
        if (!isDisabledReported_) {
            isDisabledReported_ = true;
            Log::Warning(LogRenderTrace,
                         "Render traces are refused in this world because the console variable "
                         "{Variable} is off",
                         "render_trace.enabled");
        }

        return Request::Failure(ErrorCode::Unsupported);
    }

    if (!onDone.IsBound()) {
        return Request::Failure(ErrorCode::InvalidArgument);
    }

    auto* scene = world_ != nullptr ? world_->GetSubsystem<RenderSceneSubsystem>() : nullptr;
    if (scene == nullptr) {
        return Request::Failure(ErrorCode::NotFound);
    }

    // 요청을 넣은 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = pending_.TryEnsureCapacity(pending_.Size() + 1); !reserved) {
        return Request::Failure(reserved.Error());
    }

    auto request = scene->RequestSurfaceMaterialTrace(wanted);
    if (request) {
        (void)pending_.TryPushBack(Pending{request.Value(), Move(onDone)});
    }

    return request;
}

void RenderTraceSubsystem::Cancel(uint32 request) noexcept {
    RenderTraceDelegate dropped;
    if (!RemovePending(request, dropped)) {
        return;
    }

    if (auto* scene = world_->GetSubsystem<RenderSceneSubsystem>()) {
        scene->CancelSurfaceMaterialTrace(request);
    }
}

Result<void> RenderTraceSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void RenderTraceSubsystem::OnWorldEndPlay(World&) noexcept {
    Close();
}

void RenderTraceSubsystem::PreDeinitialize(World&) noexcept {
    // BeginPlay 전에 끝나는 World는 OnWorldEndPlay를 부르지 않는다.
    Close();
}

void RenderTraceSubsystem::OnTick(World& world, const TickContext&) noexcept {
    auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr || pending_.IsEmpty()) {
        return;
    }

    // onDone이 새로 청한 것은 다음 프레임에 실리므로 여기서 끝나지 않는다.
    SceneSurfaceMaterialTraceResult answer;
    while (scene->TakeSurfaceMaterialTrace(answer)) {
        RenderTraceDelegate onDone;
        if (!RemovePending(answer.request, onDone)) {
            continue;
        }

        RenderTraceResult result;
        static_cast<SceneSurfaceMaterialTraceResult&>(result) = answer;
        if (!answer.physicalMaterial.IsNull()) {
            auto surface = ReadTracedSurfaceType(world, answer.physicalMaterial);
            if (surface) {
                result.surfaceType = surface.Value();
            } else {
                Log::Warning(LogRenderTrace,
                             "The surface type of physical material {Asset} is unknown, the "
                             "default surface is reported: {Error}",
                             answer.physicalMaterial, ErrorCodeName(surface.Error()));
            }
        }

        (void)onDone.ExecuteIfBound(result);
    }
}

bool RenderTraceSubsystem::RemovePending(uint32 request, RenderTraceDelegate& onDone) noexcept {
    for (usize index = 0; index < pending_.Size(); ++index) {
        if (pending_[index].request == request) {
            onDone = Move(pending_[index].onDone);
            (void)pending_.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

void RenderTraceSubsystem::Close() noexcept {
    if (world_ == nullptr) {
        return;
    }

    if (auto* scene = world_->GetSubsystem<RenderSceneSubsystem>()) {
        for (const Pending& entry : pending_) {
            scene->CancelSurfaceMaterialTrace(entry.request);
        }
    }

    pending_.Clear();
    world_ = nullptr;
}

} // namespace rocks
