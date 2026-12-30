#pragma once

namespace rocks {

class World;
struct SkeletalMeshPortInstanceData;

// 원천 컴포넌트·시스템에서 변환 원천을 읽는다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 초기화 2 — UE skel cpp 2443–2453):
// systemWorldTransform, tileOffset, componentWorldTransform(소스가 Scene 컴포넌트면 그 World 변환,
// 아니면 시스템 변환). 스레드: World 소유 스레드(앞 tick·초기화).
void SkeletalMeshPortReadTransforms(SkeletalMeshPortInstanceData& state, World* world) noexcept;

// 변환 원천으로 지금 변환(행렬 둘·회전·scale)을 채운다. 메시 변환은 componentWorldTransform에
// tileOffset을 더한 것이다(StaticMesh 포트와 같은 식 — 9.20.5절 "변환").
ROCKS_ENGINEPLUME_API void
SkeletalMeshPortApplyTransforms(SkeletalMeshPortInstanceData& state) noexcept;

// 지금 변환을 이전 변환 칸 넷에 옮긴다.
ROCKS_ENGINEPLUME_API void
SkeletalMeshPortKeepPrevious(SkeletalMeshPortInstanceData& state) noexcept;

} // namespace rocks
