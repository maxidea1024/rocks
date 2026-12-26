#include "AnimationPath.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace animation_path {

constexpr char Separator = AnimationPathSeparator.Data()[0];

const AnimationCallSettings* FindCall(const AnimationGraphData& graph, Name name) noexcept {
    for (const AnimationCallNode& call : graph.program->Calls()) {
        if (call.settings->name == name) {
            return call.settings;
        }
    }

    return nullptr;
}

// path가 "root/…"인지다. 이름은 대소문자를 가리지 않는다.
bool StartsInside(StringView path, StringView root) noexcept {
    const usize size = root.ByteCount();
    return path.ByteCount() > size && path.Data()[size] == Separator &&
           path.StartsWith(root, StringComparison::IgnoreAsciiCase);
}

// path에서 후처리 그래프의 앞을 뗀다. makeName은 뒤의 글자를 이름으로 바꾼다.
template <typename MakeName>
Result<Optional<Name>> TakePostProcess(NamePool& names, Name path, MakeName makeName) noexcept {
    using Taken = Result<Optional<Name>>;
    const auto text = names.Acquire(path);
    if (!text) {
        return Taken::Failure(text.Error());
    }

    const StringView whole = text.Value().View();
    const StringView root = AnimationPostProcessPathName;
    if (whole.ByteCount() == root.ByteCount() &&
        whole.StartsWith(root, StringComparison::IgnoreAsciiCase)) {
        return Taken::Success(Optional<Name>(Name()));
    }

    if (!StartsInside(whole, root)) {
        return Taken::Success(Optional<Name>());
    }

    const usize start = root.ByteCount() + 1;
    auto name = makeName(whole.SliceBytes(start, whole.ByteCount() - start));
    if (!name) {
        return Taken::Failure(name.Error());
    }

    // 빈 이름으로 돌려주면 "PostProcess"와 같아진다.
    return name.Value().IsNone() ? Taken::Failure(ErrorCode::InvalidArgument)
                                 : Taken::Success(Optional<Name>(name.Value()));
}

} // namespace animation_path

Result<AnimationPathParts> SplitAnimationPath(NamePool& names, Name path) noexcept {
    using Parts = Result<AnimationPathParts>;
    auto text = names.Acquire(path);
    if (!text) {
        return Parts::Failure(text.Error());
    }

    const StringView whole = text.Value().View();
    usize end = whole.ByteCount();
    while (end > 0 && whole.Data()[end - 1] != animation_path::Separator) {
        --end;
    }

    AnimationPathParts parts;
    if (end == 0) {
        parts.name = path;
        return Parts::Success(parts);
    }

    // 앞이 비면 주 그래프로 잘못 찾는다.
    if (end == 1 || end == whole.ByteCount()) {
        return Parts::Failure(ErrorCode::NotFound);
    }

    auto graph = names.TryFind(whole.SliceBytes(0, end - 1));
    if (!graph) {
        return Parts::Failure(graph.Error());
    }

    auto name = names.TryFind(whole.SliceBytes(end, whole.ByteCount() - end));
    if (!name) {
        return Parts::Failure(name.Error());
    }

    if (graph.Value().IsNone()) {
        return Parts::Failure(ErrorCode::NotFound);
    }

    parts.graph = graph.Value();
    parts.name = name.Value();
    return Parts::Success(parts);
}

Result<Name> JoinAnimationPath(NamePool& names, Allocator& allocator, Name outer,
                               Name name) noexcept {
    if (outer.IsNone()) {
        return Result<Name>::Success(name);
    }

    auto outerText = names.Acquire(outer);
    if (!outerText) {
        return Result<Name>::Failure(outerText.Error());
    }

    auto nameText = names.Acquire(name);
    if (!nameText) {
        return Result<Name>::Failure(nameText.Error());
    }

    StringBuilder<> text(allocator);
    text.Append(outerText.Value().View())
        .Append(AnimationPathSeparator)
        .Append(nameText.Value().View());
    if (text.HasFailed()) {
        return Result<Name>::Failure(text.Status().Error());
    }

    return names.TryIntern(text.View());
}

Result<AnimationPathTarget> ResolveAnimationPath(const AnimationGraphData& main, Name path,
                                                 StringView root) noexcept {
    using Target = Result<AnimationPathTarget>;
    NamePool& names = main.program->Names();
    auto text = names.Acquire(path);
    if (!text) {
        return Target::Failure(text.Error());
    }

    const StringView whole = text.Value().View();
    AnimationPathTarget target;
    target.graph = &main;
    if (!root.IsEmpty() && !animation_path::StartsInside(whole, root)) {
        return Target::Failure(ErrorCode::NotFound);
    }

    const usize start = root.IsEmpty() ? 0 : root.ByteCount() + 1;
    usize first = start;
    for (usize end = start; end < whole.ByteCount(); ++end) {
        if (whole.Data()[end] != animation_path::Separator) {
            continue;
        }

        auto name = names.TryFind(whole.SliceBytes(first, end - first));
        if (!name) {
            return Target::Failure(name.Error());
        }

        const AnimationCallSettings* const call =
            animation_path::FindCall(*target.graph, name.Value());
        if (call == nullptr) {
            return Target::Failure(ErrorCode::NotFound);
        }

        if (call->isLayer) {
            AnimationPathTarget layer;
            layer.passesLayer = true;
            return Target::Success(layer);
        }

        target.graph = target.graph->graphs[call->graph].Get();
        target.caller = call;
        first = end + 1;
    }

    if (first == 0) {
        target.name = path;
        return Target::Success(target);
    }

    auto name = names.TryFind(whole.SliceBytes(first, whole.ByteCount() - first));
    if (!name) {
        return Target::Failure(name.Error());
    }

    target.name = name.Value();
    return target.name.IsNone() ? Target::Failure(ErrorCode::NotFound) : Target::Success(target);
}

bool IsPostProcessAnimationPath(NamePool& names, Name path) noexcept {
    const auto text = names.Acquire(path);
    return text && animation_path::StartsInside(text.Value().View(), AnimationPostProcessPathName);
}

Result<Optional<Name>> TakePostProcessAnimationPath(NamePool& names, Name path) noexcept {
    return animation_path::TakePostProcess(
        names, path, [&names](StringView name) noexcept { return names.TryIntern(name); });
}

Result<Optional<Name>> FindPostProcessAnimationPath(NamePool& names, Name path) noexcept {
    return animation_path::TakePostProcess(
        names, path, [&names](StringView name) noexcept { return names.TryFind(name); });
}

uint32 AnimationPathDepth(NamePool& names, Name path) noexcept {
    const auto text = names.Acquire(path);
    if (!text) {
        return 0;
    }

    uint32 depth = 0;
    for (const char letter : text.Value().View()) {
        depth += letter == animation_path::Separator ? 1 : 0;
    }

    return depth;
}

bool IsInsideAnimationPath(NamePool& names, Name path, Name outer) noexcept {
    const auto inside = names.Acquire(path);
    const auto outside = names.Acquire(outer);
    if (!inside || !outside) {
        return false;
    }

    const StringView text = inside.Value().View();
    const usize size = outside.Value().View().ByteCount();
    if (text.ByteCount() <= size || text.Data()[size] != animation_path::Separator) {
        return false;
    }

    // 이름은 대소문자를 가리지 않는다.
    const auto start = names.TryFind(text.SliceBytes(0, size));
    return start && start.Value() == outer;
}

} // namespace rocks
