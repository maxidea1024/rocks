#pragma once

#include "MaterialGraphFixture.h"
#include "MaterialNodeTestSupport.h"

#include <Core/Move.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialSchema/MaterialNodeLibrary.h>

// 모듈이 등록한 노드로 번역하는 시험 환경이다(Docs/Design/Terrain 14.6.1절).
namespace material_node_test_support {

using namespace material_graph_fixture;

// 시험 노드를 등록한 라이브러리와 그 노드가 든 카탈로그다.
struct RegisteredEnv {
    explicit RegisteredEnv(ModuleLease lease = {}) noexcept
        : RegisteredEnv(TestNodeModule(Move(lease))) {
    }

    // desc를 시험 노드 대신 등록한다.
    explicit RegisteredEnv(MaterialNodeModuleDesc desc) noexcept : library(env.allocator) {
        auto registered = RegisterMaterialNodes(Move(desc), library);
        if (!registered) {
            return;
        }

        registration = Move(registered.Value());
        auto current = library.Current();
        if (!current) {
            return;
        }

        nodes = Move(current.Value());
        ready = env.ready;
        for (const MaterialNodeGroup& group : nodes->RegisteredGroups()) {
            ready =
                ready &&
                env.catalog.RegisterGroups(env.registry, env.schema, group.definitions, {})
                    .IsOk() &&
                env.catalog.RegisterGroups(env.registry, env.functionSchema, group.definitions, {})
                    .IsOk();
        }
    }

    MaterialTranslationInput InputOf(GraphFixture& fixture,
                                     const MaterialTraitsDesc& traits) noexcept {
        MaterialTranslationInput input{fixture.document, env.catalog, env.names,
                                       traits,           TestAssetId, {}};
        input.nodes = nodes.Get();
        return input;
    }

    bool Translate(GraphFixture& fixture, MaterialTranslation& out,
                   const MaterialTraitsDesc& traits = Traits()) noexcept {
        return fixture.ready &&
               TranslateMaterial(env.allocator, InputOf(fixture, traits), out).IsOk();
    }

    TranslatorEnv env;
    MaterialNodeLibrary library;
    MaterialNodeRegistration registration;
    SharedPtr<const MaterialNodeSnapshot> nodes;
    bool ready = false;
};

} // namespace material_node_test_support
