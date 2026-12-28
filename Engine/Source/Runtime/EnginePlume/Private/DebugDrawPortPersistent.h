#pragma once

namespace rocks {

struct DebugDrawPortInstanceData;
struct PlumePortInstanceContext;

// DebugDrawPort 지속 도형이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.7절 — UE HandlePersistentShapes·FDebugPrim_PersistentShape). 뒤 tick이 부른다.
// 스레드: 게임 스레드(뒤 tick).
namespace debug_draw_persistent {

// 결합이 더한 key를 스크립트 태그로 찾아 state.shapes를 채운다(resolvedShapes가 거짓이고 key가
// 있을 때만). 할당 실패면 도형 없이 찾음 끝으로 두고 경고를 초기화마다 한 번 남긴다.
void Resolve(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context) noexcept;

// 찾은 도형마다 태그 값(없으면 그리기 기본값)으로 선을 더한다.
void Draw(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context) noexcept;

} // namespace debug_draw_persistent

} // namespace rocks
