#pragma once

#include "AnimationGraphAssetTestScene.h"

#include <Animation/Tests/BlendTestSupport.h>
#include <AnimationGraphTools/AnimationGraphCook.h>
#include <AnimationTools/AnimationBlendCook.h>
#include <AnimationTools/AnimationClipCook.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>

// 그래프와 그래프가 쓰는 에셋을 쿠킹하고 다시 읽는 시험의 환경이다(Docs/Design/AnimationGraph
// 13.13절).
namespace animation_graph_tools_test {

struct CookedFile {
    explicit CookedFile(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

inline constexpr usize PackageCount = 6;

// 스켈레톤, 클립 둘, 커브, 블렌드, 그래프의 차례로 쓴 패키지 파일이다.
struct CookedFiles {
    explicit CookedFiles(Allocator& allocator) noexcept
        : files{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)} {
    }

    Array<uint8> files[PackageCount];
};

struct GraphCookFixture : GraphAssetScene {
    GraphCookFixture() noexcept
        : bulk(env.Memory()), profile(env.Memory()), entry(env.Memory()),
          processor(env.Memory(), env.nodes) {
        ready = ready && profile.id.TryAssign("Windows").IsOk();
    }

    Result<void> Cook(const CookProcessor& cook, const blend_test::SceneAsset& target, uint64 id,
                      CookedFile& out, const AssetIndex* index = nullptr) noexcept {
        entry.id = asset_test::FixedId(id);
        CookContext context;
        context.allocator = &env.Memory();
        context.registry = &Registry();
        context.access = Access();
        context.package = target.package;
        context.entry = &entry;
        context.index = index;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return cook.Cook(context);
    }

    Result<void> CookGraph(CookedFile& out, const AssetIndex* index = nullptr) noexcept {
        return Cook(processor, asset, GraphPackageId, out, index);
    }

    // 그래프와 그래프가 쓰는 에셋을 모두 쿠킹한다.
    bool CookAll(CookedFiles& out) noexcept {
        const DefaultCookProcessor fallback;
        const AnimationClipCookProcessor clipCook;
        const AnimationBlendCookProcessor blendCook;
        struct Step {
            const CookProcessor& processor;
            const blend_test::SceneAsset& asset;
            uint64 id;
        };

        const Step steps[PackageCount] = {
            {fallback, scene.skeleton, SkeletonPackageId}, {clipCook, scene.swing, SwingPackageId},
            {clipCook, scene.recover, RecoverPackageId},   {fallback, scene.curve, CurvePackageId},
            {blendCook, scene.blend, BlendPackageId},      {processor, asset, GraphPackageId},
        };
        for (usize index = 0; index < PackageCount; ++index) {
            CookedFile file(env.Memory());
            if (!Cook(steps[index].processor, steps[index].asset, steps[index].id, file)) {
                return false;
            }

            out.files[index] = asset_test::Copy(env.Memory(), file.sink.Bytes());
        }

        return true;
    }

    // 쿠킹이 code로 실패하고 패키지를 쓰지 않는지다.
    bool CookFails(AssetDiagnosticCode code, uint64 detail = 0, AssetId related = {},
                   const AssetIndex* index = nullptr) noexcept {
        CookedFile out(env.Memory());
        const auto cooked = CookGraph(out, index);
        return !cooked && cooked.Error() == ErrorCode::InvalidArgument &&
               out.sink.Bytes().IsEmpty() && out.failure.code == code &&
               out.failure.asset == asset_test::FixedId(GraphPackageId) &&
               out.failure.detail == detail && out.failure.related == related;
    }

    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    AnimationGraphCookProcessor processor;
};

// files를 target에 읽고 마지막 패키지의 그래프를 준다. 앞의 다섯은 그래프가 쓰는 에셋이다.
struct LoadedGraph {
    LoadedGraph(ToolsEnv& env, Span<Array<uint8>> files, PackageKind kind) noexcept
        : nodes(env.nodes), registry(*env.assets.target) {
        if (!asset_test::LoadAll(env.assets, registry, files, kind, nullptr, roots, handles)) {
            return;
        }

        auto found =
            registry.FindObject(registry.OwnerAccess(), handles[PackageCount - 1], StringView());
        if (found) {
            graphHandle = found.Value();
            graph = asset_test::Pointer<AnimationGraph>(registry, graphHandle);
        }
    }

    // 재생하는 쪽처럼 자료를 읽는다.
    Result<void> Read(AnimationGraphData& out) noexcept {
        return ReadAnimationGraphData(registry, registry.OwnerAccess(), *graph, out, nodes);
    }

    bool SetClipAt(usize index, ObjectHandle clip) noexcept {
        return asset_test::WithBorrow<AnimationGraph>(
            registry, graphHandle, [&](AnimationGraph& value) noexcept {
                return registry
                    .SetReferenceAt(registry.OwnerAccess(), graphHandle, value.clips, index, clip)
                    .IsOk();
            });
    }

    const AnimationNodeRegistry& nodes;
    ObjectRegistry& registry;
    ObjectHandle graphHandle;
    RootRef<Object> roots[PackageCount];
    ObjectHandle handles[PackageCount];
    AnimationGraph* graph = nullptr;
};

// 에셋 없이 프로그램만 있는 자료다.
inline SharedPtr<const AnimationGraphData> LoadGraphProgram(ToolsEnv& env,
                                                            Span<const uint8> bytes) noexcept {
    auto loaded = LoadAnimationProgram(bytes, env.nodes, env.assets.names, env.Memory());
    auto data = SharedPtr<AnimationGraphData>::TryMake(env.Memory(), env.Memory());
    if (!loaded || !data) {
        return SharedPtr<const AnimationGraphData>();
    }

    data.Value()->program = Move(loaded.Value());
    return SharedPtr<const AnimationGraphData>(Move(data.Value()));
}

} // namespace animation_graph_tools_test
