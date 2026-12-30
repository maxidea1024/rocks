#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.h>
#include <Base/InitializerList.h>

// 동기 그룹 속성의 컴파일이다(Docs/Design/AnimationGraph 18.2절).
namespace animation_sync_compile_tests {

using namespace animation_graph_tools_test;
using Role = AnimationSyncRole;

inline constexpr Guid SyncClip{3, 1};
inline constexpr Guid SyncBlend{3, 2};

// 클립이나 블렌드를 쓰는 노드의 속성이다.
template <typename T>
Array<uint8> Synced(ToolsEnv& env, AssetId T::* asset, Guid id, AnimationSyncMethod method,
                    StringView group, Role role) noexcept {
    T properties;
    properties.*asset = {id};
    properties.syncMethod = method;
    properties.syncGroup = group.IsEmpty() ? Name() : env.N(group);
    properties.syncRole = role;
    return env.Save(properties);
}

// 네 노드 가운데 하나를 출력에 이은 그래프다.
struct SyncedNode {
    SyncedNode(ToolsEnv& env, StringView key, AnimationSyncMethod method, StringView group,
               Role role) noexcept
        : scene(env) {
        scene.AddAsset(AnimationReferenceKind::Clip, SyncClip);
        scene.AddAsset(AnimationReferenceKind::Blend, SyncBlend, AnimationPoseSpace::Pose, 1);
        node = scene.Add(key, Properties(env, key, method, group, role));
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    }

    static Array<uint8> Properties(ToolsEnv& env, StringView key, AnimationSyncMethod method,
                                   StringView group, Role role) noexcept {
        if (key == AnimationClipNodeKey) {
            return Synced(env, &AnimationClipNodeProperties::clip, SyncClip, method, group, role);
        }

        if (key == AnimationBlendNodeKey) {
            return Synced(env, &AnimationBlendNodeProperties::blend, SyncBlend, method, group,
                          role);
        }

        if (key == AnimationClipSampleNodeKey) {
            return Synced(env, &AnimationClipSampleProperties::clip, SyncClip, method, group, role);
        }

        return Synced(env, &AnimationBlendSampleProperties::blend, SyncBlend, method, group, role);
    }

    GraphScene scene;
    Guid node;
};

inline constexpr StringView SyncedKeys[] = {AnimationClipNodeKey, AnimationBlendNodeKey,
                                            AnimationClipSampleNodeKey,
                                            AnimationBlendSampleNodeKey};

TEST(AnimationSyncCompile_AGroupNeedsAName) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView key : SyncedKeys) {
        SyncedNode missing(env, key, AnimationSyncMethod::Group, "", Role::CanLead);
        CHECK(missing.scene.FailsOnlyWith(Code::EmptyName, missing.node));
        // 이름을 쓰지 않는 방법이면 비어 있어도 된다.
        for (const AnimationSyncMethod method :
             {AnimationSyncMethod::None, AnimationSyncMethod::Graph}) {
            SyncedNode unused(env, key, method, "", Role::CanLead);
            CHECK(unused.scene.Compile() && unused.scene.diagnostics.items.IsEmpty());
        }

        SyncedNode named(env, key, AnimationSyncMethod::Group, "Feet", Role::AlwaysLead);
        REQUIRE(named.scene.Compile());
        CHECK(named.scene.diagnostics.items.IsEmpty() && named.scene.Load());
    }
}

TEST(AnimationSyncCompile_SamplesOnlyLead) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView key : SyncedKeys) {
        const bool isSample =
            key == AnimationClipSampleNodeKey || key == AnimationBlendSampleNodeKey;
        for (uint32 index = 0; index < AnimationSyncRoleCount; ++index) {
            const auto role = static_cast<Role>(index);
            SyncedNode synced(env, key, AnimationSyncMethod::Group, "Feet", role);
            if (isSample && !CanSampleTakeSyncRole(role)) {
                CHECK(synced.scene.FailsOnlyWith(Code::InvalidProperties, synced.node));
            } else {
                CHECK(synced.scene.Compile() && synced.scene.diagnostics.items.IsEmpty());
            }
        }
    }
}

TEST(AnimationSyncCompile_TheSyncNodeNeedsAName) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView group : {StringView(""), StringView("Feet")}) {
        AnimationSyncNodeProperties properties;
        properties.syncGroup = group.IsEmpty() ? Name() : env.N(group);
        GraphScene scene(env);
        const Guid node = scene.Add(AnimationSyncNodeKey, env.Save(properties));
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", node, "Source");
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        if (group.IsEmpty()) {
            CHECK(scene.FailsOnlyWith(Code::EmptyName, node));
        } else {
            REQUIRE(scene.Compile());
            CHECK(scene.diagnostics.items.IsEmpty() && scene.Load());
        }
    }
}

} // namespace animation_sync_compile_tests
