#include "SkeletalMeshPortMeshFill.h"

#include "EnginePlumeLog.h"
#include "SkeletalMeshPortInstanceData.h"
#include "SkeletalMeshPortSettings.h"

#include <Animation/BoneHierarchy.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// SkeletalMesh 포트 인스턴스의 뼈·소켓 칸 채우기다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 초기화 6–8 — UE Init 2163–2278).
namespace rocks {

namespace {

// text 이름(에셋 이름표)의 뼈다. 없으면 −1이다.
int32 FindBone(const PoseSkeleton& bones, NamePool* pool, StringView text) noexcept {
    if (pool == nullptr) {
        return -1;
    }

    auto name = pool->TryFind(text);
    return name ? bones.FindBone(name.Value()) : -1;
}

// 이름 목록 글에 이름 하나를 더한다(", " 사이).
Result<void> AppendName(String& list, StringView name) noexcept {
    if (!list.IsEmpty()) {
        if (auto added = list.TryAppend(", "); !added) {
            return added;
        }
    }

    return list.TryAppend(name);
}

} // namespace

// 9.21.5절 초기화 6·7: 제외 뼈와 필터 뼈 목록이다.
Result<void> SkeletalMeshPortFillBones(SkeletalMeshPortInstanceData& state,
                                       const SkeletalMeshPortSettings& settings, NamePool* pool,
                                       StringView system, Allocator& allocator) noexcept {
    const PoseSkeleton& bones = *state.bones;
    const uint32 count = bones.BoneCount();
    state.excludedBone = -1;
    if (!settings.excludeBoneName.IsEmpty()) {
        state.excludedBone = FindBone(bones, pool, settings.excludeBoneName.View());
        if (state.excludedBone < 0) {
            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort of system {System} is missing bone {Bone}; "
                         "it may not exclude what you want. Mesh {Mesh}",
                         system, settings.excludeBoneName.View(), state.meshAsset);
        }
    }

    state.filteredAndUnfilteredBones.Clear();
    state.filteredBoneCount = 0;
    if (settings.filteredBones.IsEmpty()) {
        state.unfilteredBoneCount = static_cast<int32>(count) - (state.excludedBone >= 0 ? 1 : 0);
        return Result<void>::Success();
    }

    // 목록 원소는 uint16이다 — MeshMaxBones가 BuildPoseSkeleton의 상한이다.
    static_assert(MeshMaxBones <= 65535);
    Array<bool> front(allocator);
    if (auto sized = front.TryResize(count); !sized) {
        return sized;
    }

    if (auto reserved =
            state.filteredAndUnfilteredBones.TryReserve(settings.filteredBones.Size() + count);
        !reserved) {
        return reserved;
    }

    String missing(allocator);
    for (const String& text : settings.filteredBones) {
        const int32 bone = FindBone(bones, pool, text.View());
        if (bone < 0) {
            if (auto added = AppendName(missing, text.View()); !added) {
                return added;
            }

            continue;
        }

        // 같은 이름이 둘이면 둘 다 들어간다(UE와 같다).
        (void)state.filteredAndUnfilteredBones.TryPushBack(static_cast<uint16>(bone));
        front[static_cast<usize>(bone)] = true;
    }

    state.filteredBoneCount = static_cast<int32>(state.filteredAndUnfilteredBones.Size());
    for (uint32 bone = 0; bone < count; ++bone) {
        if (!front[bone] && static_cast<int32>(bone) != state.excludedBone) {
            (void)state.filteredAndUnfilteredBones.TryPushBack(static_cast<uint16>(bone));
        }
    }

    state.unfilteredBoneCount =
        static_cast<int32>(state.filteredAndUnfilteredBones.Size()) - state.filteredBoneCount;
    if (!missing.IsEmpty()) {
        // UE는 verbose일 때만 알린다 — 조용한 실패 금지라 늘 알린다(PUD368).
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not find filtered "
                     "bones {Bones} on mesh {Mesh}",
                     system, missing.View(), state.meshAsset);
    }

    return Result<void>::Success();
}

// 9.21.5절 초기화 8: 필터 소켓이다. 컴포넌트가 있으면 소켓의 뼈 상대 값, 없으면 기준 pose
// component 값(뼈 이름이 먼저 — UE GetComposedRefPoseMatrix)이고 뼈 −1이다.
Result<void> SkeletalMeshPortFillSockets(SkeletalMeshPortInstanceData& state,
                                         const SkeletalMeshPortSettings& settings, NamePool* pool,
                                         StringView system, Allocator& allocator) noexcept {
    const PoseSkeleton& bones = *state.bones;
    state.filteredSockets.Clear();
    state.filteredSocketBoneOffset = static_cast<int32>(bones.BoneCount());
    if (auto reserved = state.filteredSockets.TryReserve(settings.filteredSockets.Size());
        !reserved) {
        return reserved;
    }

    const Span<const Transform3f> reference = bones.ReferenceComponent();
    String missing(allocator);
    for (const String& text : settings.filteredSockets) {
        SkeletalMeshPortSocket socket;
        socket.local = Transform3f::Identity();
        auto name = pool != nullptr ? pool->TryFind(text.View())
                                    : Result<Name>::Failure(ErrorCode::NotFound);
        bool found = false;
        if (name) {
            if (!state.componentValid) {
                const int32 bone = bones.FindBone(name.Value());
                if (bone >= 0) {
                    socket.local = reference[static_cast<usize>(bone)];
                    found = true;
                }
            }

            const int32 index = found ? -1 : bones.FindSocket(name.Value());
            if (index >= 0) {
                const PoseSocket& pose = bones.Sockets()[static_cast<usize>(index)];
                found = true;
                if (state.componentValid) {
                    socket.local = pose.local;
                    socket.bone = pose.bone;
                } else {
                    // 크기를 둔다(컴포넌트 길과 같은 값 — 고침, PUD368 (aa)).
                    socket.local = pose.bone >= 0
                                       ? Transform3f::MultiplyDiscardShear(
                                             pose.local, reference[static_cast<usize>(pose.bone)])
                                       : pose.local;
                }
            }
        }

        if (!found) {
            if (auto added = AppendName(missing, text.View()); !added) {
                return added;
            }
        }

        (void)state.filteredSockets.TryPushBack(socket);
    }

    if (!missing.IsEmpty()) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not find filtered "
                     "sockets {Sockets} on mesh {Mesh}",
                     system, missing.View(), state.meshAsset);
    }

    return Result<void>::Success();
}

} // namespace rocks
