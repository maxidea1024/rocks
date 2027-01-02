#include <HlodBuild/HlodBuildPart.h>

namespace rocks {

namespace {

struct PartChoice {
    StringView builder{};
    bool keepsMaterials = false;
};

PartChoice ChoosePart(const HlodSource& source, StringView layerBuilder) noexcept {
    // 메시가 없는 종류(지형)는 인스턴스로도, 삼각형을 모아서도 그릴 수 없다.
    if (!source.mesh.IsNull()) {
        switch (source.batching) {
        case HlodBatching::None:
            break;
        case HlodBatching::Instances:
            return {HlodInstancesBuilderName, false};
        case HlodBatching::MeshSections:
            return {HlodMergeBuilderName, true};
        }
    }

    return {source.builder.IsEmpty() ? layerBuilder : source.builder.View(), false};
}

Result<HlodBuildPart*> FindOrAddPart(Allocator& allocator, const PartChoice& choice,
                                     Array<HlodBuildPart>& parts) noexcept {
    using Found = Result<HlodBuildPart*>;
    for (HlodBuildPart& part : parts) {
        if (part.keepsMaterials == choice.keepsMaterials && part.builder.View() == choice.builder) {
            return Found::Success(&part);
        }
    }

    HlodBuildPart part(allocator);
    part.keepsMaterials = choice.keepsMaterials;
    if (auto named = part.builder.TryAssign(choice.builder); !named) {
        return Found::Failure(named.Error());
    }

    if (auto added = parts.TryPushBack(Move(part)); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(&parts[parts.Size() - 1]);
}

} // namespace

StringView HlodLayerBuilderName(HlodLayerKind kind, StringView custom) noexcept {
    switch (kind) {
    case HlodLayerKind::Instances:
        return HlodInstancesBuilderName;
    case HlodLayerKind::Merge:
        return HlodMergeBuilderName;
    case HlodLayerKind::Simplify:
        return HlodSimplifyBuilderName;
    case HlodLayerKind::Wrap:
        return HlodWrapBuilderName;
    case HlodLayerKind::Custom:
        break;
    }

    return custom;
}

Result<void> SplitHlodSources(Allocator& allocator, StringView layerBuilder,
                              Array<HlodSource>& sources, Array<HlodBuildPart>& parts) noexcept {
    for (HlodSource& source : sources) {
        auto part = FindOrAddPart(allocator, ChoosePart(source, layerBuilder), parts);
        if (!part) {
            return Result<void>::Failure(part.Error());
        }

        if (auto added = part.Value()->sources.TryPushBack(Move(source)); !added) {
            return added;
        }
    }

    sources.Clear();
    return Result<void>::Success();
}

} // namespace rocks
