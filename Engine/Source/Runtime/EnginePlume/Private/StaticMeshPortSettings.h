#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <World/SoftEntityId.h>

namespace rocks {

// StaticMeshPort 칸의 실행 사본이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.2절). MakeRuntime이 한 번 채우고 실행 객체가 바꾸지 않는다. 이름 칸(User binding·소켓
// 필터)은 포트 Registry 이름표의 글로 옮긴다 — User 저장소·메시 에셋은 다른 이름표를 쓴다.
// previewMesh는 편집기 데이터 빌드에서만 채운다(아니면 빈 참조).
struct StaticMeshPortSettings {
    explicit StaticMeshPortSettings(Allocator& allocator) noexcept
        : sourceActor(allocator), defaultMesh(allocator), previewMesh(allocator),
          allowedMaterialSlots(allocator), lodIndexUser(allocator), meshParameter(allocator),
          filteredSockets(allocator) {
    }

    PlumeStaticMeshSourceMode sourceMode = PlumeStaticMeshSourceMode::Default;
    ObjectHandle sourceComponent;
    SoftEntityId sourceActor;
    SoftObjectRef<StaticMesh> defaultMesh;
    SoftObjectRef<StaticMesh> previewMesh;
    Array<int32> allowedMaterialSlots;
    bool captureTransformsPerFrame = true;
    bool usePhysicsBodyVelocity = false;
    bool allowSamplingFromStreamingLods = false;
    int32 lodIndex = 0;
    // "User." 이름이다(비면 묶지 않음).
    String lodIndexUser;
    String meshParameter;
    int32 instanceIndex = -1;
    Array<String> filteredSockets;
};

} // namespace rocks
