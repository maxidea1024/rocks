#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Polyte/TerrainPolyteGroupCounts.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>

namespace rocks {

class TerrainWorldSubsystem;
class World;
struct TerrainMaterialParameterValue;

// World 하나의 지형 Polyte 메시를 만들고 지운다(Docs/Design/Terrain 16.7절).
// TerrainWorldSubsystem이 하나를 갖고 Tick마다 돌린다. enablePolyte인 지형 Actor의 component를
// 묶음으로 나누고, 저장된 묶음(TerrainProxy::polyteGroups)이 지금 지형과 맞으면 그 메시를 만들어
// component에 잇는다. 무엇으로 그릴지는 렌더러가 view마다 정한다. 렌더 연결이 없는
// World(서버)에서는 아무것도 하지 않는다.
//
// 지형이나 렌더 연결이 바뀐 Tick에만 지형을 훑는다. 에디터는 저장된 해시를 지금 데이터와 견준
// 뒤에만 메시를 쓴다. 해시는 앞 Tick 뒤로 바뀌지 않은 묶음만, Tick마다 MaxHashesPerTick까지 구한다.
//
// 사용 예(상세 패널):
//   if (auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>()) {
//       const TerrainPolyteGroupCounts counts = terrains->Polyte().Counts(world, terrainActor);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainPolyteSystem {
public:
    static constexpr uint32 MaxHashesPerTick = 4;

    TerrainPolyteSystem() noexcept;
    ~TerrainPolyteSystem();

    TerrainPolyteSystem(const TerrainPolyteSystem&) = delete;
    TerrainPolyteSystem& operator=(const TerrainPolyteSystem&) = delete;

    // 지형 Actor proxy의 묶음 상태다. null이면 World의 모든 묶음이다. 마지막 Tick에서 본 상태이고,
    // 메시를 다 읽었는지만 지금 본다.
    TerrainPolyteGroupCounts Counts(World& world, ObjectHandle proxy = {}) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 지형 Actor proxy의 지금 속성과 scale이 정하는 메시 설정이다. 이 시스템이 저장된 묶음과
    // 견주는 값이고, 저장 전 처리가 묶음에 적는 값이다.
    //
    // 사용 예(묶음 적기):
    //   auto settings = TerrainPolyteSystem::DecideSettings(world, terrains, proxy);
    //
    // 오류: proxy가 지형 색인에 없거나 지형의 자리를 모르면 NotFound, 지형이 아니면 World::With의
    // 오류, 정할 수 없는 속성이나 scale이면 InvalidArgument.
    static Result<TerrainPolyteSettings>
    DecideSettings(World& world, TerrainWorldSubsystem& terrains, ObjectHandle proxy) noexcept;
#endif

private:
    friend class TerrainWorldSubsystem;

    struct State;

    Result<void> Initialize() noexcept;
    // 메시와 Actor는 World가 지운다.
    void Deinitialize() noexcept;
    // inputSerial은 TerrainWorldSubsystem의 렌더 입력 번호다. 앞서 본 번호와 연결이 그대로고
    // 기다리는 것이 없으면 아무것도 하지 않는다.
    void Tick(World& world, TerrainWorldSubsystem& terrains, uint64 inputSerial) noexcept;
    // 렌더 연결이 없는 프레임이다. 다음 Tick에 모두 다시 본다.
    void Idle() noexcept;
    // 다음 프레임에 할 일이 남았는지다(WorldSubsystem::WantsEditorFrame).
    bool HasPendingWork(World& world, uint64 inputSerial) const noexcept;

    // proxy의 머티리얼 값 하나가 바뀌었다(TerrainProxy::SetMaterialParameter). 메시의 머티리얼에
    // 바로 넣는다. 넣지 못하면 다음 Tick에 새로 만든다.
    void ApplyMaterialParameter(World& world, ObjectHandle proxy,
                                const TerrainMaterialParameterValue& value, uint64 previousRevision,
                                uint64 revision) noexcept;

    // mesh에 이어진 component의 custom primitive data가 바뀌었다. component들이 하나씩 바뀌는
    // 동안의 값을 견주지 않도록 다음 Tick에 한 번 옮긴다(Docs/Design/Renderer 58.7절).
    void CustomPrimitiveDataChanged(ObjectHandle mesh) noexcept;

    // 지형의 정점 공간 → world다(TerrainWorldSubsystem::FrameOf).
    static Optional<Transform> FrameOf(TerrainWorldSubsystem& terrains,
                                       const Guid& terrain) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks
