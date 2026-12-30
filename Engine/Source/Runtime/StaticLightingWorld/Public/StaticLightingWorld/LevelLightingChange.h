#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 등록부 바뀜 알림의 종류다(Docs/Design/Ignis 14.6.8절). 알림은 찾기 결과가 달라지는 대상 Level마다
// 온다.
// - Registered: 그 Level의 조명이 찾아지게 됐다. 자기 자료를 올렸을 때, 그때 편입된 인스턴스 Level
//   전부, 자료가 올라 있을 때 편입된 인스턴스 Level, 자료를 내린 뒤에도 다른 자료가 남았을 때의
//   인스턴스 Level 전부(남은 자료로 다시 찾는다)다. 렌더러는 그 Level proxy를 다시 만들고 볼륨을
//   합친다.
// - Unregistering: 그 Level의 조명이 곧 사라진다(사본은 아직 유효). 렌더러는 볼륨을 빼고 쥔 결과를
//   놓는다.
// - ValidityChanged: 에디터 유효성 판정이 달라졌을 수 있다(UpdateValidity — 14.9.10절). 자료는
//   그대로다. 렌더러는 그 Level의 proxy마다 FindValid…를 다시 물어 결과가
//   달라진 것만 다시 만든다. 인스턴스 자신의 transform 변화는 알리지 않으므로 렌더러가 transform
//   갱신을 처리할 때 다시 묻는다. 쿠킹한 게임은 보내지 않는다.
enum class LevelLightingChange : uint8 {
    Registered,
    Unregistering,
    ValidityChanged
};

// 등록부 바뀜 listener다(LevelLightingRegistry::AddChangeListener). 알림 안에서는 찾기만 한다 —
// 등록부를 바꾸는 호출(listener 더하기·지우기, BindManager)은 Busy이고, World 구조를 바꾸지 않는다.
using LevelLightingChangeListener = void (*)(void* owner, World& world, ObjectHandle level,
                                             LevelLightingChange change) noexcept;

} // namespace rocks
