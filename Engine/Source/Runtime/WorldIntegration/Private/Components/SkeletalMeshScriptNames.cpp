#include "SkeletalMeshScriptNames.h"

#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::skeletal_mesh_script {

namespace {

constexpr LogCategory LogSkeletalMeshScriptNames{"WorldIntegration.SkeletalMeshScriptNames"};

// "PostProcess", 부르는 노드들, 파라미터다. 이보다 긴 경로에는 아무것도 없다.
constexpr uint32 MaxPathParts = AnimationMaxCallDepth + 2;

NamePool* WorldNames(const SkeletalMeshComponent& mesh) noexcept {
    return mesh.HasWorld() ? mesh.GetWorld().Objects().Names() : nullptr;
}

bool IsPostProcess(StringView text) noexcept {
    const StringView post = AnimationPostProcessPathName;
    return text.ByteCount() == post.ByteCount() &&
           text.StartsWith(post, StringComparison::IgnoreAsciiCase);
}

// "None"과 "_5"는 pool에 없어도 빈 이름으로 찾아진다. 빈 이름은 경로에 있을 수 없다.
bool IsKnownPart(const NamePool& names, StringView part) noexcept {
    const auto found = names.TryFind(part);
    return IsPostProcess(part) || (found && !found.Value().IsNone());
}

// path가 이름 둘 이상을 이은 것이고 그 이름이 모두 pool에 있는지다. 모르는 이름이 든 경로에는
// 아무것도 없다.
bool IsKnownPath(const NamePool& names, StringView path) noexcept {
    uint32 parts = 1;
    usize first = 0;
    for (usize end = 0; end < path.ByteCount(); ++end) {
        if (path.Data()[end] != AnimationPathSeparator.Data()[0]) {
            continue;
        }

        if (++parts > MaxPathParts || !IsKnownPart(names, path.SliceBytes(first, end - first))) {
            return false;
        }

        first = end + 1;
    }

    return parts > 1 && IsKnownPart(names, path.SliceBytes(first, path.ByteCount() - first));
}

// 이미 아는 이름으로 된 text를 pool에 넣는다.
Name InternKnown(const SkeletalMeshComponent& mesh, NamePool& names, StringView text) noexcept {
    auto name = names.TryIntern(text);
    if (!name) {
        Log::Warning(LogSkeletalMeshScriptNames,
                     "Animation path {Path} asked by a script of skeletal mesh component #{Slot} "
                     "could not be looked up: {Error}",
                     text, mesh.Handle().slot, ErrorCodeName(name.Error()));
        return Name{};
    }

    return name.Value();
}

} // namespace

Result<Name> InternName(const SkeletalMeshComponent& mesh, StringView text) noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name{});
    }

    NamePool* names = WorldNames(mesh);
    return names != nullptr ? names->TryIntern(text)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

Name FindName(const SkeletalMeshComponent& mesh, StringView text) noexcept {
    NamePool* const names = text.IsEmpty() ? nullptr : WorldNames(mesh);
    if (names == nullptr) {
        return Name{};
    }

    if (auto found = names->TryFind(text); found) {
        return found.Value();
    }

    return IsPostProcess(text) ? InternKnown(mesh, *names, text) : Name{};
}

Name FindParameterPath(const SkeletalMeshComponent& mesh, StringView text) noexcept {
    if (const Name found = FindName(mesh, text); !found.IsNone()) {
        return found;
    }

    NamePool* const names = text.IsEmpty() ? nullptr : WorldNames(mesh);
    return names != nullptr && IsKnownPath(*names, text) ? InternKnown(mesh, *names, text) : Name{};
}

Result<void> CopyNameText(const SkeletalMeshComponent& mesh, Name name, String& out) noexcept {
    if (name.IsNone()) {
        return out.TryAssign({});
    }

    NamePool* names = WorldNames(mesh);
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto lease = names->Acquire(name);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

} // namespace rocks::skeletal_mesh_script
