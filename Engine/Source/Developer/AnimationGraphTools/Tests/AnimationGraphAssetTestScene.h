#pragma once

#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>
#include <AnimationGraphTools/AnimationGraphReferences.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <NodeGraph/GraphMigration.h>

// 그래프 에셋을 쓰는 시험의 환경이다(Docs/Design/AnimationGraph 13.13절): 스켈레톤, 클립 둘,
// 블렌드, 커브, 그것을 가리키는 그래프 에셋 하나.
namespace animation_graph_tools_test {

using blend_test::BlendPackageId;
using blend_test::CurvePackageId;
using blend_test::RecoverPackageId;
using blend_test::SkeletonPackageId;
using blend_test::SwingPackageId;

inline constexpr uint64 GraphPackageId = 0x8120;
inline constexpr uint64 MissingPackageId = 0x8199;

inline Guid AssetGuid(uint64 packageId) noexcept {
    return asset_test::FixedId(packageId).value;
}

// 시험 장면의 패키지를 연다.
struct SceneOpener final : CookDependencyOpener {
    explicit SceneOpener(const blend_test::BlendScene& scene) noexcept
        : entries{{SwingPackageId, scene.swing.package},
                  {RecoverPackageId, scene.recover.package},
                  {CurvePackageId, scene.curve.package},
                  {BlendPackageId, scene.blend.package}} {
    }

    // 장면 밖에서 만든 패키지도 연다.
    void Add(uint64 id, ObjectHandle package) noexcept {
        REQUIRE(count < MaxEntries);
        entries[count++] = {id, package};
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        ++opens;
        if (id == broken) {
            if (failure != nullptr) {
                failure->code = AssetDiagnosticCode::InvalidPath;
            }

            return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
        }

        for (const Entry& entry : Span<const Entry>(entries, count)) {
            if (asset_test::FixedId(entry.id) == id) {
                return Result<ObjectHandle>::Success(entry.package);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    struct Entry {
        uint64 id = 0;
        ObjectHandle package{};
    };

    static constexpr usize MaxEntries = 16;
    Entry entries[MaxEntries];
    usize count = 4;
    AssetId broken;
    uint32 opens = 0;
};

struct GraphAssetScene {
    GraphAssetScene() noexcept
        : scene(env.assets, *env.assets.source), opener(scene), diagnostics(env.Memory()) {
        ready = env.ready && scene.ready && scene.Create<AnimationGraph>(GraphPackageId, asset) &&
                SetSkeleton(scene.skeleton.object);
    }

    ObjectRegistry& Registry() noexcept {
        return *env.assets.source;
    }

    ObjectAccessContext Access() noexcept {
        return env.assets.source->OwnerAccess();
    }

    AnimationGraph& Graph() noexcept {
        return GraphOf(asset);
    }

    AnimationGraph& GraphOf(const blend_test::SceneAsset& target) noexcept {
        AnimationGraph* graph = asset_test::Pointer<AnimationGraph>(Registry(), target.object);
        if (graph == nullptr) {
            platform::Fatal("Animation graph test asset is missing");
        }

        return *graph;
    }

    bool SetSkeleton(ObjectHandle skeleton) noexcept {
        return SetSkeletonOf(asset, skeleton);
    }

    bool SetSkeletonOf(const blend_test::SceneAsset& target, ObjectHandle skeleton) noexcept {
        return Registry()
            .SetReference(Access(), target.object, GraphOf(target).skeleton, skeleton)
            .IsOk();
    }

    // content의 문서와 파라미터를 에셋에 옮긴다. 배치는 비워 둔다. 컴파일과 쿠킹은 배치를 보지
    // 않아야 한다.
    void Put(GraphScene& content) noexcept {
        PutInto(asset, content);
    }

    void PutInto(const blend_test::SceneAsset& target, GraphScene& content) noexcept {
        CHECK(nodegraph::CanonicalizeGraphDocument(content.document, nullptr, env.assets.names,
                                                   env.Memory()));
        AnimationGraph& graph = GraphOf(target);
        graph.document = Move(content.document);
        graph.parameters = Move(content.parameters);
    }

    // 클립 둘, 블렌드, 커브를 모두 쓰는 그래프를 넣는다.
    void PutFullGraph() noexcept {
        GraphScene content(env);
        content.AddParameter("Speed", AnimationValueType::Float, 0.25f);
        const Guid speed = content.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
        const Guid curve =
            content.Add("Animation.Curve", env.CurveAsset(AssetGuid(CurvePackageId)));
        content.Connect(speed, "Value", curve, "Value");
        // 배열은 노드의 순서가 아니라 id 순이다.
        const Guid recover =
            content.Add(AnimationClipNodeKey, env.ClipAsset(AssetGuid(RecoverPackageId)));
        const Guid swing =
            content.Add(AnimationClipNodeKey, env.ClipAsset(AssetGuid(SwingPackageId)));
        const Guid blend =
            content.Add(AnimationBlendNodeKey, env.BlendAsset(AssetGuid(BlendPackageId)));
        const Guid clips = content.Add(AnimationTwoWayBlendNodeKey);
        const Guid all = content.Add(AnimationTwoWayBlendNodeKey);
        content.Connect(recover, "Pose", clips, "A");
        content.Connect(swing, "Pose", clips, "B");
        content.Connect(curve, "Result", clips, "Weight");
        content.Connect(clips, "Pose", all, "A");
        content.Connect(blend, "Pose", all, "B");
        content.Connect(all, "Pose", content.Add(AnimationOutputNodeKey), "Result");
        Put(content);
    }

    Result<void> Sync(bool& changed, AssetDiagnostic* failure = nullptr) noexcept {
        return SyncOf(asset, changed, failure);
    }

    Result<void> SyncOf(const blend_test::SceneAsset& target, bool& changed,
                        AssetDiagnostic* failure = nullptr) noexcept {
        AnimationGraphReferenceContext context;
        context.registry = &Registry();
        context.access = Access();
        context.opener = &opener;
        context.catalog = &env.documentNodes.Catalog();
        context.nodes = &env.documentNodes.Registry();
        context.failure = failure;
        return SyncAnimationGraphReferences(context, target.object, changed);
    }

    // 배열을 맞추고 바뀌었는지 본다.
    bool SyncChanges() noexcept {
        bool changed = false;
        CHECK(Sync(changed));
        return changed;
    }

    Result<void> Update() noexcept {
        return UpdateOf(asset);
    }

    Result<void> UpdateOf(const blend_test::SceneAsset& target) noexcept {
        diagnostics.items.Clear();
        return UpdateAnimationGraphProgram(Registry(), Access(), target.object, env.documentNodes,
                                           env.Memory(), diagnostics);
    }

    // 편집기가 저장하기 전에 하는 일이다.
    bool Prepare() noexcept {
        bool changed = false;
        return Sync(changed).IsOk() && Update().IsOk() && diagnostics.items.IsEmpty();
    }

    bool SetClipAt(usize index, ObjectHandle clip) noexcept {
        return asset_test::WithBorrow<AnimationGraph>(
            Registry(), asset.object, [&](AnimationGraph& graph) noexcept {
                return Registry()
                    .SetReferenceAt(Access(), asset.object, graph.clips, index, clip)
                    .IsOk();
            });
    }

    ToolsEnv env;
    blend_test::BlendScene scene;
    blend_test::SceneAsset asset;
    SceneOpener opener;
    nodegraph::GraphDiagnosticList diagnostics;
    bool ready = false;
};

// 핀 이름을 바꾼 뒤 버전을 올린 게임 노드다. 버전 1의 핀은 Amount다.
inline constexpr AnimationNodePin ScalePins[] = {
    AnimationInputPin("Value", AnimationPinType::Float),
    AnimationInputPin("Factor", AnimationPinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

inline void EvaluateScale(AnimationValueContext&, const void*, Span<const AnimationValueSlot> in,
                          Span<AnimationValueSlot> out) noexcept {
    out[0] = AnimationValueSlot::FromFloat(in[0].AsFloat() * in[1].AsFloat());
}

inline Result<void> MigrateScale(const nodegraph::NodeMigrationInput& input,
                                 nodegraph::NodeMigrationResult& out) noexcept {
    auto from = input.names.TryIntern("Amount");
    auto to = input.names.TryIntern("Factor");
    if (!from || !to) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.schemaVersion = 2;
    nodegraph::PinKeyRename rename;
    rename.from = from.Value();
    rename.to = to.Value();
    return out.renames.TryPushBack(rename);
}

// RefuseToMigrate를 부른 횟수다. 시험 스레드에서만 쓴다.
inline int32 RefusedMigrations = 0;

inline Result<void> RefuseToMigrate(const nodegraph::NodeMigrationInput&,
                                    nodegraph::NodeMigrationResult&) noexcept {
    ++RefusedMigrations;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

inline constexpr StringView ScaleNodeKey = "Test.Scale";

inline AnimationNodeType ScaleNode(nodegraph::MigrateFn migrate = &MigrateScale) noexcept {
    AnimationNodeType type;
    type.key = ScaleNodeKey;
    type.version = 2;
    type.pins = ScalePins;
    type.evaluate = &EvaluateScale;
    type.migrate = migrate;
    type.displayName = "Scale";
    return type;
}

} // namespace animation_graph_tools_test
