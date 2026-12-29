#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <World/SoftEntityId.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

// SkeletalMeshPort 칸의 실행 사본이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.2절). MakeRuntime이 한 번 채우고 실행 객체가 바꾸지
// 않는다. 이름 칸(태그·User binding·영역·뼈·소켓)은 포트 Registry 이름표의 글로 옮긴다 — World·메시
// 에셋은 다른 이름표를 쓴다. previewMesh는 편집기 데이터 빌드에서만 채운다(아니면 빈 참조).
struct SkeletalMeshPortSettings {
    explicit SkeletalMeshPortSettings(Allocator& allocator) noexcept
        : sourceActor(allocator), defaultMesh(allocator), previewMesh(allocator),
          componentTags(allocator), meshParameter(allocator), samplingRegions(allocator),
          filteredBones(allocator), filteredSockets(allocator), excludeBoneName(allocator) {
    }

    PlumeSkeletalMeshSourceMode sourceMode = PlumeSkeletalMeshSourceMode::Default;
    ObjectHandle sourceComponent;
    SoftEntityId sourceActor;
    SoftObjectRef<SkeletalMesh> defaultMesh;
    SoftObjectRef<SkeletalMesh> previewMesh;
    // None이 아닌 태그다. anyTag는 태그 칸이 비었거나 None이 있다는 뜻이다(태그 검사 없음 — UE
    // ConvertToValid).
    Array<String> componentTags;
    bool anyTag = true;
    // 고를 컴포넌트 클래스다(비면 SkeletalMeshComponent).
    ClassRef<SkinnedMeshComponent> componentClass;
    // "User." 이름이다(비면 묶지 않음).
    String meshParameter;
    PlumeSkeletalMeshSkinningMode skinningMode = PlumeSkeletalMeshSkinningMode::SkinOnTheFly;
    Array<String> samplingRegions;
    int32 wholeMeshLod = -1;
    Array<String> filteredBones;
    Array<String> filteredSockets;
    // 제외 뼈 이름이다(excludeBone이 거짓이거나 None이면 빈 글).
    String excludeBoneName;
    int32 uvSetIndex = 0;
    bool requireCurrentFrameData = true;
    bool readDeformedGeometry = true;
};

} // namespace rocks
