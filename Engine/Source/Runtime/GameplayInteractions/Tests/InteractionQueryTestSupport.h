#pragma once

#include "GameplayInteractionTestSupport.h"

#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryGenerator.generated.h>
#include <Ai/Eqs/EnvQueryOption.generated.h>
#include <Ai/Eqs/EnvQueryOption.h>
#include <Ai/Eqs/EnvQueryTemplate.h>

namespace rocks::interaction_test {

// 생성기 Generator 하나인 질의 에셋이다. tree와 같은 registry에 있고 tree보다 오래 살지 못한다.
template <class Generator>
struct InteractionQuery {
    explicit InteractionQuery(InteractionTree& owner, uint64 id) noexcept : tree(owner) {
        state_tree_test::TreeScene& scene = tree.scene;
        auto made =
            NewPackage(scene.registry, scene.access, asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return;
        }

        const ObjectHandle package = made.Value().Handle();
        if (!scene.packages.TryPushBack(Move(made.Value()))) {
            return;
        }

        const ObjectHandle query =
            asset_test::Make<EnvQuery>(scene.registry, TypeIdOf<EnvQuery>(), package, "");
        const ObjectHandle option = scene.Sub<EnvQueryOption>(query);
        const ObjectHandle node = scene.Sub<Generator>(query);
        generator = tree.Get<Generator>(node);
        const bool linked =
            generator != nullptr &&
            asset_test::WithBorrow<EnvQuery>(
                scene.registry, query,
                [&](EnvQuery& value) noexcept {
                    return scene.registry.AddReference(scene.access, query, value.options, option)
                        .IsOk();
                }) &&
            asset_test::WithBorrow<EnvQueryOption>(
                scene.registry, option, [&](EnvQueryOption& value) noexcept {
                    return scene.registry.SetReference(scene.access, option, value.generator, node)
                        .IsOk();
                });
        asset = linked ? query : ObjectHandle{};
    }

    Result<SharedPtr<const EnvQueryTemplate>> Build() noexcept {
        return BuildEnvQueryTemplate(tree.scene.registry, tree.scene.access, asset,
                                     tree.scene.env.allocator);
    }

    InteractionTree& tree;
    // 만들지 못했으면 null이다.
    ObjectHandle asset;
    Generator* generator = nullptr;
};

} // namespace rocks::interaction_test
