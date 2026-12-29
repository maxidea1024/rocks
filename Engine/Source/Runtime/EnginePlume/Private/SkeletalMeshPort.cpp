#include <EnginePlume/SkeletalMeshPort.h>

#include "EnginePlumeAllocator.h"
#include "PlumePortFieldCopy.h"
#include "SkeletalMeshPortRuntime.h"
#include "SkeletalMeshPortSettings.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>

// SkeletalMeshPort다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.2절 —
// UE UNiagaraDataInterfaceSkeletalMesh Equals 2690·CopyToInternal 2722).
namespace rocks {

namespace {

using plume_port_fields::CopyActor;
using plume_port_fields::CopyValues;
using plume_port_fields::NameText;
using plume_port_fields::NameTexts;
using plume_port_fields::SameActor;
using plume_port_fields::SameValues;

bool SameSkeletalMesh(const SoftObjectRef<SkeletalMesh>& a,
                      const SoftObjectRef<SkeletalMesh>& b) noexcept {
    return plume_port_fields::SameRef(a, b);
}

// 태그 칸을 실행 사본으로 옮긴다(9.21.4절 "고를 수 있는 컴포넌트" — UE ConvertToValid): 칸이
// 비었거나 None이 있으면 anyTag(태그 검사 없음), 아니면 태그 글 목록이다.
Result<void> CopyTags(NamePool* names, const Array<Name>& tags, SkeletalMeshPortSettings& settings,
                      Allocator& allocator) noexcept {
    settings.anyTag = tags.IsEmpty();
    for (const Name tag : tags) {
        if (tag.IsNone()) {
            settings.anyTag = true;
        }
    }

    if (settings.anyTag) {
        settings.componentTags.Clear();
        return Result<void>::Success();
    }

    if (auto reserved = settings.componentTags.TryReserve(tags.Size()); !reserved) {
        return reserved;
    }

    for (const Name tag : tags) {
        String text(allocator);
        if (auto copied = NameText(names, tag, text); !copied) {
            return copied;
        }

        // 용량을 잡았으므로 실패하지 않는다.
        (void)settings.componentTags.TryPushBack(Move(text));
    }

    return Result<void>::Success();
}

} // namespace

SkeletalMeshPort::SkeletalMeshPort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator),
#if ROCKS_WITH_EDITOR_DATA
      previewMesh(allocator),
#endif
      defaultMesh(allocator), sourceActor(allocator), componentTags(allocator),
      samplingRegions(allocator), filteredBones(allocator), filteredSockets(allocator) {
}

bool SkeletalMeshPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const SkeletalMeshPort&>(other);
#if ROCKS_WITH_EDITOR_DATA
    if (!SameSkeletalMesh(port.previewMesh, previewMesh)) {
        return false;
    }
#endif
    return port.sourceMode == sourceMode && SameSkeletalMesh(port.defaultMesh, defaultMesh) &&
           SameActor(port.sourceActor, sourceActor) &&
           SameValues(port.componentTags, componentTags) &&
           port.optionalComponentClass == optionalComponentClass &&
           port.meshUserParameter.name == meshUserParameter.name &&
           port.skinningMode == skinningMode && SameValues(port.samplingRegions, samplingRegions) &&
           port.wholeMeshLod == wholeMeshLod && SameValues(port.filteredBones, filteredBones) &&
           SameValues(port.filteredSockets, filteredSockets) &&
           port.excludeBoneName == excludeBoneName && port.excludeBone == excludeBone &&
           port.uvSetIndex == uvSetIndex &&
           port.requireCurrentFrameData == requireCurrentFrameData &&
           port.readDeformedGeometry == readDeformedGeometry &&
           port.sourceComponent_ == sourceComponent_;
}

Result<void> SkeletalMeshPort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<SkeletalMeshPort&>(destination);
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

    if (auto copied = CopyValues(componentTags, port.componentTags); !copied) {
        return copied;
    }

    if (auto copied = CopyValues(samplingRegions, port.samplingRegions); !copied) {
        return copied;
    }

    if (auto copied = CopyValues(filteredBones, port.filteredBones); !copied) {
        return copied;
    }

    if (auto copied = CopyValues(filteredSockets, port.filteredSockets); !copied) {
        return copied;
    }

    port.sourceMode = sourceMode;
    port.optionalComponentClass = optionalComponentClass;
    port.meshUserParameter.name = meshUserParameter.name;
    port.skinningMode = skinningMode;
    port.wholeMeshLod = wholeMeshLod;
    port.excludeBoneName = excludeBoneName;
    port.excludeBone = excludeBone;
    port.uvSetIndex = uvSetIndex;
    port.requireCurrentFrameData = requireCurrentFrameData;
    port.readDeformedGeometry = readDeformedGeometry;
    port.sourceComponent_ = sourceComponent_;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
SkeletalMeshPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Allocator& allocator = detail::EnginePlumeAllocator();
    SkeletalMeshPortSettings settings(allocator);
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

    if (auto copied = CopyTags(names, componentTags, settings, allocator); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameText(names, meshUserParameter.name, settings.meshParameter); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameTexts(names, samplingRegions.View(), settings.samplingRegions); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameTexts(names, filteredBones.View(), settings.filteredBones); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = NameTexts(names, filteredSockets.View(), settings.filteredSockets); !copied) {
        return fail(copied.Error());
    }

    // 제외 뼈는 토글이 켜졌을 때만 쓴다(UE bExcludeBone).
    if (excludeBone) {
        if (auto copied = NameText(names, excludeBoneName, settings.excludeBoneName); !copied) {
            return fail(copied.Error());
        }
    }

    settings.sourceMode = sourceMode;
    settings.sourceComponent = sourceComponent_;
    settings.componentClass = optionalComponentClass;
    settings.skinningMode = skinningMode;
    settings.wholeMeshLod = wholeMeshLod;
    settings.uvSetIndex = uvSetIndex;
    settings.requireCurrentFrameData = requireCurrentFrameData;
    settings.readDeformedGeometry = readDeformedGeometry;
    auto made = UniquePtr<SkeletalMeshPortRuntime>::TryMake(allocator, allocator, Move(settings));
    if (!made) {
        return fail(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

Result<void>
SkeletalMeshPort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    const bool usesDefault = sourceMode == PlumeSkeletalMeshSourceMode::Default ||
                             sourceMode == PlumeSkeletalMeshSourceMode::DefaultMeshOnly;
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
