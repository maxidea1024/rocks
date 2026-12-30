#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigConnector.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/ControlRigModuleEntry.h>
#include <ControlRig/ControlRigVariable.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 프로그램의 크기 상한(byte)이다. 넘으면 컴파일이 실패한다.
inline constexpr uint32 RigMaxProgramBytes = 1048576;

// 컨트롤 rig 에셋이다(Docs/Design/ControlRig 8.1절, UE UControlRigBlueprint). 본과 컨트롤과 커브의
// 계층, 그리고 그것을 움직이는 노드 그래프가 있다. 본은 이름으로만 적어 본 이름이 같은 여러 메시가
// 함께 쓴다.
//
// 커넥터가 있으면 다른 rig에 끼울 수 있는 모듈 rig이고, 모듈이 있으면 그것들을 이어 만든 조립
// rig다(18장). 둘 다일 수는 없다. 조립 rig의 그래프에는 이벤트가 없다.
//
// 편집기는 문서와 변수를 고치고, 저장할 때와 쿠킹할 때 컴파일해 program을 쓴다. 실행은
// ReadControlRigData가 만든 자료를 읽는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Control Rig")
class ROCKS_CONTROLRIG_API ControlRig final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlRig(Allocator& allocator) noexcept;

    // 계층의 요소다. 차례가 실행 중의 번호다.
    ROCKS_PROPERTY() Array<ControlRigElement> elements;
    // 컨트롤인 요소마다 이름이 같은 것이 하나씩 있다.
    ROCKS_PROPERTY() Array<ControlRigControl> controls;
    // 모듈이 밖의 요소를 받는 이름이다. 기본 커넥터가 하나 있다.
    ROCKS_PROPERTY(Edit, Category = "Modules", MaxElements = 256)
    Array<ControlRigConnector> connectors;
    // 끼운 모듈이다. 부모가 먼저 돌고, 부모가 같으면 이 목록의 차례로 돈다.
    ROCKS_PROPERTY(Edit, Category = "Modules", MaxElements = 256)
    StructRefArray<ControlRigModuleEntry> modules;

#if ROCKS_WITH_EDITOR_DATA
    // 실행은 프로그램에 든 것을 읽는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Control Rig", MaxElements = 4096)
    Array<ControlRigVariable> variables;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
    // 편집기가 rig를 보일 SkeletalMesh와 본을 가져온 Skeleton이다. 비워도 된다. ControlRig는 그
    // 모듈들을 모르므로 타입을 좁히지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> previewMesh;
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> skeletonSource;
#endif

    // 문서와 변수를 컴파일한 바이트다(RigProgramFile). 컴파일하지 않았거나 실패했으면 비어 있다.
    // 손으로 고치지 않는다.
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> program;
};

} // namespace rocks
