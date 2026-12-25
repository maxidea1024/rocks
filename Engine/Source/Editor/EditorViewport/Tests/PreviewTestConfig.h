#pragma once

#include <Config/ConfigContext.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

namespace editor_viewport_test {

using namespace rocks;

// 스킨 메시가 LOD를 고를 때 읽는 CVar의 설정 문맥이다. 만든 스레드에 묶인다.
struct PreviewConfig {
    PreviewConfig(Allocator& allocator, TypeRegistry& types) noexcept
        : names(allocator), objects(allocator, types, {0x4D45534843464721ull, 1}, Named(names)) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        config::ConfigContextOptions options;
        options.releaseRules = false;
        auto created =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        ready = ready && created.IsOk();
        if (created) {
            context = Move(created.Value());
            ready = ready && context->Initialize().IsOk() &&
                    RegisterWorldIntegrationSettings(*context).IsOk() && context->Sync().IsOk();
        }
    }

    ~PreviewConfig() {
        context.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    static RegistryOptions Named(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> context;
    bool ready = false;
};

} // namespace editor_viewport_test
