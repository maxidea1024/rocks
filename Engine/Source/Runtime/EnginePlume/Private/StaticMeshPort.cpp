#include <EnginePlume/StaticMeshPort.h>

#include "EnginePlumeAllocator.h"
#include "StaticMeshPortRuntime.h"
#include "StaticMeshPortSettings.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>

// StaticMeshPort다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.2절 — UE
// UNiagaraDataInterfaceStaticMesh Equals·CopyToInternal).
namespace rocks {

namespace {

bool SameMesh(const SoftObjectRef<StaticMesh>& a, const SoftObjectRef<StaticMesh>& b) noexcept {
    return a.asset == b.asset && a.objectPath.View() == b.objectPath.View();
}

bool SameActor(const SoftEntityId& a, const SoftEntityId& b) noexcept {
    return a.entity == b.entity && a.subPath.View() == b.subPath.View();
}

template <class T>
bool SameValues(const Array<T>& a, const Array<T>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

template <class T>
Result<void> CopyValues(const Array<T>& from, Array<T>& to) noexcept {
    to.Clear();
    return to.TryAppend(from.View());
}

Result<void> CopyActor(const SoftEntityId& from, SoftEntityId& to) noexcept {
    if (auto copied = to.subPath.TryAssign(from.subPath.View()); !copied) {
        return copied;
    }

    to.entity = from.entity;
    return Result<void>::Success();
}

// 이름표 names의 name을 글 out으로 옮긴다(None이면 빈 글).
Result<void> NameText(NamePool* names, Name name, String& out) noexcept {
    out.Clear();
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return out.TryAssign(lease.Value().View());
}

} // namespace

StaticMeshPort::StaticMeshPort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator),
#if ROCKS_WITH_EDITOR_DATA
      previewMesh(allocator),
#endif
      defaultMesh(allocator), sourceActor(allocator), sectionFilter(allocator),
      filteredSockets(allocator) {
}

bool StaticMeshPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const StaticMeshPort&>(other);
#if ROCKS_WITH_EDITOR_DATA
    if (!SameMesh(port.previewMesh, previewMesh)) {
        return false;
    }
#endif
    return port.sourceMode == sourceMode && SameMesh(port.defaultMesh, defaultMesh) &&
           SameActor(port.sourceActor, sourceActor) &&
           SameValues(port.sectionFilter.allowedMaterialSlots,
                      sectionFilter.allowedMaterialSlots) &&
           port.captureTransformsPerFrame == captureTransformsPerFrame &&
           port.usePhysicsBodyVelocity == usePhysicsBodyVelocity &&
           port.allowSamplingFromStreamingLods == allowSamplingFromStreamingLods &&
           port.lodIndex == lodIndex &&
           port.lodIndexUserParameter.name == lodIndexUserParameter.name &&
           port.meshParameterBinding.name == meshParameterBinding.name &&
           port.instanceIndex == instanceIndex &&
           SameValues(port.filteredSockets, filteredSockets) &&
           port.sourceComponent_ == sourceComponent_;
}

Result<void> StaticMeshPort::CopyToInternal(const PlumePortCopyTarget& target,
                                            PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<StaticMeshPort&>(destination);
#if ROCKS_WITH_EDITOR_DATA
    if (auto copied = port.previewMesh.TryAssign(previewMesh); !copied) {
        return copied;
    }
#endif
    if (auto copied = port.defaultMesh.TryAssign(defaultMesh); !copied) {
        return copied;
    }

    if (auto copied = CopyActor(sourceActor, port.sourceActor); !copied) {
        return copied;
    }

    if (auto copied =
            CopyValues(sectionFilter.allowedMaterialSlots, port.sectionFilter.allowedMaterialSlots);
        !copied) {
        return copied;
    }

    if (auto copied = CopyValues(filteredSockets, port.filteredSockets); !copied) {
        return copied;
    }

    port.sourceMode = sourceMode;
    port.captureTransformsPerFrame = captureTransformsPerFrame;
    port.usePhysicsBodyVelocity = usePhysicsBodyVelocity;
    port.allowSamplingFromStreamingLods = allowSamplingFromStreamingLods;
    port.lodIndex = lodIndex;
    port.lodIndexUserParameter.name = lodIndexUserParameter.name;
    port.meshParameterBinding.name = meshParameterBinding.name;
    port.instanceIndex = instanceIndex;
    port.sourceComponent_ = sourceComponent_;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
StaticMeshPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Allocator& allocator = detail::EnginePlumeAllocator();
    StaticMeshPortSettings settings(allocator);
    NamePool* names = source.registry != nullptr ? source.registry->Names() : nullptr;
    auto fail = [](ErrorCode error) noexcept { return RuntimeResult::Failure(error); };
    if (auto copied = settings.defaultMesh.TryAssign(defaultMesh); !copied) {
        return fail(copied.Error());
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto copied = settings.previewMesh.TryAssign(previewMesh); !copied) {
        return fail(copied.Error());
    }
#endif
    if (auto copied = CopyActor(sourceActor, settings.sourceActor); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = CopyValues(sectionFilter.allowedMaterialSlots, settings.allowedMaterialSlots);
        !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameText(names, lodIndexUserParameter.name, settings.lodIndexUser); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameText(names, meshParameterBinding.name, settings.meshParameter); !copied) {
        return fail(copied.Error());
    }

    if (auto reserved = settings.filteredSockets.TryReserve(filteredSockets.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const Name socket : filteredSockets) {
        String text(allocator);
        if (auto copied = NameText(names, socket, text); !copied) {
            return fail(copied.Error());
        }

        // 용량을 잡았으므로 실패하지 않는다.
        (void)settings.filteredSockets.TryPushBack(Move(text));
    }

    settings.sourceMode = sourceMode;
    settings.sourceComponent = sourceComponent_;
    settings.captureTransformsPerFrame = captureTransformsPerFrame;
    settings.usePhysicsBodyVelocity = usePhysicsBodyVelocity;
    settings.allowSamplingFromStreamingLods = allowSamplingFromStreamingLods;
    settings.lodIndex = lodIndex;
    settings.instanceIndex = instanceIndex;
    auto made = UniquePtr<StaticMeshPortRuntime>::TryMake(allocator, allocator, Move(settings));
    if (!made) {
        return fail(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

Result<void>
StaticMeshPort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    const bool usesDefault = sourceMode == PlumeStaticMeshSourceMode::Default ||
                             sourceMode == PlumeStaticMeshSourceMode::DefaultMeshOnly;
    if (!usesDefault || defaultMesh.IsNull()) {
        return Result<void>::Success();
    }

    SoftObjectRef<Object> value(out.GetAllocator());
    if (auto assigned = value.TryAssign(defaultMesh.asset, defaultMesh.objectPath.View());
        !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(value));
}

} // namespace rocks
