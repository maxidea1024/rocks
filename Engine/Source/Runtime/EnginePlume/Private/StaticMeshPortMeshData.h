#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
class StaticMesh;
struct StaticMeshPortInstanceData;

// LOD 고르기다(UE CalculateLODIndex 695 — Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절). requested는 User 값 또는 lodIndex(음수면 뒤에서
// 센다)다. 고른 LOD 번호, 범위 밖이면 −1이다. minLod에 하한 m을 둔다.
ROCKS_ENGINEPLUME_API int32 StaticMeshPortSelectLod(const StaticMesh& mesh, int32 requested,
                                                    bool allowStreamingLods,
                                                    int32& minLod) noexcept;

// 인스턴스가 찾은 메시의 객체 handle(에셋 Registry)이다: User 에셋 값이면 그 handle, 경로가 비면
// lease 대표 객체, 아니면 경로의 상주 객체다. 없으면 빈 handle이다. 스레드: Game 스레드.
ObjectHandle StaticMeshPortMeshObject(const AssetManager& manager,
                                      const StaticMeshPortInstanceData& state) noexcept;

} // namespace rocks
