#pragma once

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>

#include "../Private/EnginePlumeVariables.h"
#include "../Private/StaticMeshPortInstanceData.h"
#include "../Private/StaticMeshPortRuntime.h"
#include "../Private/StaticMeshPortSettings.h"
#include "EnginePlumeStaticMeshWorldRig.h"

#include <string.h>

// StaticMesh 포트 World 시험의 포트 실행 객체와 변수 틀이다. World·에셋 틀(StaticMeshWorldRig)은
// EnginePlumeStaticMeshWorldRig.h에 있다.
namespace rocks::engine_plume_static_mesh_world_test {

// 효과 인스턴스에 붙인 StaticMesh 포트 실행 객체 하나다(묶음처럼 0으로 채운 16 byte 정렬 블록).
// Rebuild는 묶음의 다시 만들기(지우고 다시 초기화)와 같다.
struct MeshPortInstance {
    MeshPortInstance(Allocator& allocator, StaticMeshPortSettings settings,
                     const PlumeSystemInstance* instance,
                     const PlumeCompiledSystemData* compiled = nullptr) noexcept
        : runtime(allocator, Move(settings)) {
        plume_hand_test::Need(instance != nullptr, "static mesh port test needs an instance");
        context.instance = instance;
        context.compiled = compiled;
        Init();
    }

    ~MeshPortInstance() noexcept {
        Destroy();
    }

    MeshPortInstance(const MeshPortInstance&) = delete;
    MeshPortInstance& operator=(const MeshPortInstance&) = delete;

    void Init() noexcept {
        memset(storage, 0, sizeof(storage));
        auto initialized = runtime.InitInstance(storage, context);
        initError = initialized ? ErrorCode::None : initialized.Error();
        live = initialized.IsOk();
    }

    void Destroy() noexcept {
        if (live) {
            runtime.DestroyInstance(storage, context);
            live = false;
        }
    }

    void Rebuild() noexcept {
        Destroy();
        Init();
    }

    StaticMeshPortInstanceData& State() noexcept {
        return *reinterpret_cast<StaticMeshPortInstanceData*>(storage);
    }

    // 앞 tick이다(참이면 다시 만들기 요청).
    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, WorldFrameSecondsFloat);
    }

    bool MeshValid() noexcept {
        return live && State().meshValid;
    }

    int32 VertexCount() noexcept {
        return live && State().lod.HasValue() ? static_cast<int32>(State().lod->VertexCount()) : 0;
    }

    StaticMeshPortRuntime runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(StaticMeshPortInstanceData)];
    ErrorCode initError = ErrorCode::None;
    bool live = false;
};

// 시험 설정이다(allocator는 rig 것).
inline StaticMeshPortSettings MeshSettings(StaticMeshWorldRig& rig, PlumeStaticMeshSourceMode mode,
                                           uint64 defaultMesh = 0) noexcept {
    StaticMeshPortSettings settings(rig.allocator);
    settings.sourceMode = mode;
    if (defaultMesh != 0) {
        plume_hand_test::Need(settings.defaultMesh.TryAssign(FixedId(defaultMesh), {}).IsOk(),
                              "default mesh was not set");
    }

    return settings;
}

// EnginePlume CVar를 콘솔로 바꾸는 설정이다(DebugDraw 시험과 같은 틀). 소멸 때 시험이 바꾼 값을
// 기본값으로 되돌린다.
struct StaticMeshVariables {
    StaticMeshVariables() noexcept : fixture(rocks::test::config::DevelopmentRules()) {
        plume_hand_test::Need(engine_plume_variables::Register(fixture.Context()).IsOk() &&
                                  fixture.Context().Sync().IsOk() &&
                                  fixture.Context().CompleteStartup().IsOk(),
                              "Plume test settings could not be made");
    }

    ~StaticMeshVariables() noexcept {
        CHECK(Run("plume.static_mesh.use_inline_lods_only 2"));
        CHECK(Run("plume.static_mesh.fail_data_interface false"));
    }

    bool Run(StringView line) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(line, nullptr);
        return queued && queued.Value() == config::ConsoleLineResult::Queued &&
               fixture.Context().Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
};

} // namespace rocks::engine_plume_static_mesh_world_test
