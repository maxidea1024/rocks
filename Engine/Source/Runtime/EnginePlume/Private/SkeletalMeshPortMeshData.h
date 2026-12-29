#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
struct SkeletalMeshPortInstanceData;
struct SkeletalMeshPortSettings;

// 인스턴스가 찾은 메시의 객체 handle(에셋 Registry)이다: 경로가 비면 lease 대표 객체, 아니면
// 경로의 상주 객체다. 없으면 빈 handle이다. 스레드: Game 스레드.
ObjectHandle SkeletalMeshPortMeshObject(const AssetManager& manager,
                                        const SkeletalMeshPortInstanceData& state) noexcept;

// 지금 메시로 LOD·영역 고르기를 다시 해 고른 LOD를 낸다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 tick 1 — 경고 없음). 고르기가 실패하면 −1이다.
// 오류: 메시 객체를 열지 못함(lease 회수·객체 없음).
Result<int32> SkeletalMeshPortCurrentLod(AssetManager& manager,
                                         const SkeletalMeshPortInstanceData& state,
                                         const SkeletalMeshPortSettings& settings) noexcept;

} // namespace rocks
