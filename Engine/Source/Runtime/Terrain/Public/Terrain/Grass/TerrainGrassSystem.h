#pragma once

#include <Base/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassHold.h>
#include <Terrain/Grass/TerrainGrassSystemStats.h>

namespace rocks {

class TerrainGrassTypeSource;
class TerrainWorldSubsystem;
class World;
struct ComponentAssetReady;

// World 하나의 지형 grass를 만들고 지운다(Docs/Design/Terrain 6.8.4절 — UE
// ALandscapeProxy::UpdateGrass와 ULandscapeSubsystem의 grass 부분). TerrainWorldSubsystem이 하나를
// 갖고 Tick마다 돌린다. 마지막으로 그린 카메라(World::ViewLocations) 둘레의 구역에 작업 스레드로
// 인스턴스를 놓고, 멀어진 구역을 지운다. 화면에 그리지 않는 World(서버)에서는 아무것도 하지 않는다.
//
// 입력은 지형 component의 grass map과 종류 테이블(TerrainComponent::GrassMap·GrassTypes), 지형
// Actor의 grassTypeOverrides, 콘솔 변수(TerrainGrassConsoleValues)다. 바뀌면 그 부분만 다시
// 만든다. 새것이 다 될 때까지 앞의 grass를 그대로 보인다.
//
// 사용 예(건물이 놓인 자리의 grass를 치운다):
//   if (auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>()) {
//       (void)terrains->Grass().SetExclusionBox(building, footprint);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainGrassSystem {
public:
    TerrainGrassSystem() noexcept;
    ~TerrainGrassSystem();

    TerrainGrassSystem(const TerrainGrassSystem&) = delete;
    TerrainGrassSystem& operator=(const TerrainGrassSystem&) = delete;

    // owner의 제외 상자(world 축, cm)를 정한다. 그 안에는 grass를 놓지 않는다. owner마다 하나이고
    // 다시 부르면 바꾼다. owner가 사라지면 상자도 사라진다. 상자가 닿는 구역만 다시 만든다. 오류:
    // null owner, 유한하지 않거나 뒤집힌 상자 InvalidArgument, 할당 실패 OutOfMemory, World에 붙기
    // 전 NotReady.
    Result<void> SetExclusionBox(ObjectHandle owner, const Box<double>& box) noexcept;

    // owner의 제외 상자를 없앤다. 없으면 아무것도 하지 않는다.
    void RemoveExclusionBox(ObjectHandle owner) noexcept;

    void ClearExclusionBoxes() noexcept;

    // 카메라가 곧 갈 자리(world, cm)의 grass를 심어 두고, 핸들을 놓을 때까지 지우지 않는다. 컷
    // 직후에 빈 땅이 보이지 않게 한다. 한 위치에 핸들 하나이고 여럿을 함께 쥘 수 있다. 움직이는
    // 카메라면 길의 몇 자리를 쥔다. 카메라 둘레의 grass를 만드는 속도는 그대로이고, 쥔 자리에 같은
    // 상한을 한 벌 더 쓴다. 쓰는 차례와 약속하지 않는 것은 TerrainGrassHold의 주석에 있다. 오류:
    // 유한하지 않은 위치 InvalidArgument, World에 붙기 전이나 끝난 뒤 NotReady, 할당 실패
    // OutOfMemory.
    //
    // 사용 예:
    //   auto held = terrains->Grass().HoldAround(nextCamera);
    //   if (held) { flowers_ = Move(held.Value()); }
    Result<TerrainGrassHold> HoldAround(const Vec3d& viewLocation) noexcept;

    // 참이면 grass를 네 배 빨리 만든다(UE SetGrassCreationPrioritized). 화면이 멈춰 보여도 되는
    // 동안(지형 편집 모드, 로딩 화면) 켠다.
    void SetPrioritized(bool prioritized) noexcept;

    bool IsPrioritized() const noexcept;

    // 있는 grass를 모두 지우고 처음부터 다시 만든다(UE FlushGrassComponents, 콘솔 명령
    // terrain.grass.flush). 읽지 못한 grass 종류도 다시 읽는다.
    void Flush() noexcept;

    // 저장된 에셋보다 먼저 물을 곳을 정한다. 에디터가 저장하지 않은 grass 종류를 화면에 보일 때
    // 쓴다. null이면 저장된 에셋만 읽는다. source는 다른 것으로 바꾸거나 World가 끝날 때까지 살아
    // 있어야 한다.
    //
    // 사용 예(편집 World가 열릴 때와 닫힐 때):
    //   subsystem->Grass().SetTypeSource(&openTypes_);
    //   ...
    //   subsystem->Grass().SetTypeSource(nullptr);
    void SetTypeSource(TerrainGrassTypeSource* source) noexcept;

    // source의 답이 바뀌었다. types의 종류를 다음 Tick에 다시 묻는다. 비었으면 모두다. 쓰지 않는
    // 종류는 무시한다. 새 값을 읽을 때까지, 그리고 읽지 못하면 앞의 값을 그대로 쓴다.
    void TypesChanged(Span<const AssetId> types) noexcept;

    TerrainGrassSystemStats Stats() const noexcept;

private:
    friend class TerrainWorldSubsystem;

    struct State;

    Result<void> Initialize(World& world) noexcept;
    // 도는 작업을 기다리고 모두 놓는다. 컴포넌트는 World가 지운다.
    void Deinitialize(World& world) noexcept;
    // 색인에 든 component의 grass 입력이 바뀌었거나 새로 들었다. 값은 다음 Tick에 읽는다.
    void NoteComponent(const Guid& terrain, IntVec2 key) noexcept;
    void Tick(World& world, TerrainWorldSubsystem& terrains, double deltaSeconds) noexcept;
    // 렌더 연결이 없는 프레임이다. 있는 것은 그대로 두고, 그동안의 알림은 다음 Tick에 색인 전체를
    // 다시 읽어 맞춘다.
    void Idle() noexcept;
    // 다음 프레임에 할 일이 남았는지다(WorldSubsystem::WantsEditorFrame).
    bool HasPendingWork() const noexcept;

    // 지형의 world 변환이다(TerrainWorldSubsystem::FrameOf).
    static Optional<Transform> FrameOf(TerrainWorldSubsystem& terrains,
                                       const Guid& terrain) noexcept;

    // grass 종류를 읽었다는 통지다(ComponentAssetLoader).
    static void OnTypeReady(const ComponentAssetReady& ready) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks
