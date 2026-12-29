#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
class PlumeSystemInstance;
class PlumeWorldSubsystem;
class World;

// 엔진 객체 포트 인스턴스의 World
// 쪽이다(Docs/Design/Plume/09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절): 소유
// subsystem, 그 World, 효과 컴포넌트, World 에셋 매니저(없으면 null·빈 handle).
struct PlumePortWorld {
    const PlumeWorldSubsystem* plume = nullptr;
    World* world = nullptr;
    ObjectHandle effectComponent;
    AssetManager* manager = nullptr;
};

// instance의 World 쪽이다(소유자가 PlumeWorldSubsystem이 아니면 모두 null). 스레드: Game 스레드.
PlumePortWorld PlumePortWorldOf(const PlumeSystemInstance& instance) noexcept;

// handle이 world에서 살아 있는가다(world가 null이거나 지운 객체면 거짓).
bool PlumePortAlive(World* world, ObjectHandle handle) noexcept;

} // namespace rocks
