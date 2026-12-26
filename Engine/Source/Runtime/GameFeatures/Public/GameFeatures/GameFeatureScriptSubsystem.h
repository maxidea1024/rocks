#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectRefs.h>
#include <World/World.h>

namespace rocks {

// 기능이 World에 둔 GameFeatureScript 객체의 주인이다(Docs/Design/ModularGameplay 7.4절). World가
// 어떻게 끝나든 스크립트 World보다 먼저 객체를 끝내므로, 남은 참조가 World 파괴를 막지 않는다.
// 모듈이 WorldSubsystem catalog에 올린다. 게임 World에만 있다.
//
// 사용 예:
//   auto* scripts = world.GetSubsystem<GameFeatureScriptSubsystem>();
//   auto rules = scripts->Add(world, scriptClass);
//   ...
//   scripts->Remove(world, rules.Value());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEFEATURES_API GameFeatureScriptSubsystem final : public WorldSubsystem {
public:
    static WorldSubsystemType Type() noexcept;

    explicit GameFeatureScriptSubsystem(Allocator& allocator) noexcept;

    // scriptClass의 객체를 만들고 ReceiveActivation을 부른다. 오류: GameFeatureScript의 파생이
    // 아니면 InvalidArgument, 등록되지 않은 클래스 NotFound, 스크립트가 없는 World Unsupported,
    // 그 밖은 World::CreateScriptObject의 오류다.
    Result<ObjectHandle> Add(World& world, TypeId scriptClass) noexcept;

    // ReceiveDeactivation을 부르고 객체를 끝낸다. Add가 준 것이 아니거나 이미 끝났으면(World가 끝난
    // 뒤) 아무것도 하지 않는다.
    void Remove(World& world, ObjectHandle script) noexcept;

    usize Count() const noexcept {
        return scripts_.Size();
    }

    // World가 끝날 때다. 게임을 시작하지 않은 World는 PreDeinitialize만 온다.
    void OnWorldEndPlay(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;

private:
    // 만든 역순으로 모두 끝낸다.
    void RemoveAll(World& world) noexcept;
    void RemoveAt(World& world, usize index) noexcept;

    Array<RootRef<Object>> scripts_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameFeatureScriptSubsystem, ROCKS_GAMEFEATURES_API)
