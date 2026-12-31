#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/AnimationGraphBase.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 프로그램의 크기 상한(byte)이다. 넘으면 컴파일이 실패한다.
inline constexpr uint32 AnimationMaxProgramBytes = 1048576;

// 애니메이션 그래프 에셋이다(Docs/Design/AnimationGraph 3.1·13.2절). UE 애니메이션 블루프린트의
// 애니메이션 그래프에 해당한다. 게임이 준 파라미터에서 캐릭터의 자세를 만든다.
//
// 편집기는 문서와 파라미터를 고치고, 저장할 때와 쿠킹할 때 컴파일해 program과 참조 배열을 쓴다.
// 재생은 ReadAnimationGraphData가 만든 자료를 읽는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ANIMATIONGRAPH_API AnimationGraph final : public AnimationGraphBase {
    ROCKS_GENERATED_BODY()

public:
    explicit AnimationGraph(Allocator& allocator) noexcept;

    // 그래프가 만드는 자세의 스켈레톤이다. 비어 있으면 쿠킹할 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Animation Graph") ObjectRef<Skeleton> skeleton;

#if ROCKS_WITH_EDITOR_DATA
    // 게임이 주는 값이다. 재생은 프로그램에 든 것을 읽는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Animation Graph", MaxElements = 1024)
    Array<AnimationGraphParameter> parameters;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
    // 편집기가 보여 줄 SkeletalMesh다. 비어 있거나 스켈레톤이 다르면 편집기가 고른다. 프로그램에는
    // 들어가지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> previewMesh;
    // 편집기가 이 그래프를 끼워 재생할 바깥 그래프와 그 안의 Layer 노드의 경로("Upper/Aim")다. 비어
    // 있으면 혼자 재생한다(27.5절). 프로그램에는 들어가지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<AnimationGraph> previewOuterGraph;
    ROCKS_PROPERTY(EditorOnly) Name previewLayer;
#endif

    // --- 문서에서 나온 것. 손으로 고치지 않는다 ---

    // 프로그램의 바이트다. 컴파일하지 않았거나 실패했으면 비어 있다.
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> program;
    // 노드가 쓰는 에셋이다. id 순이고 겹치지 않는다. 프로그램이 번호로 가리킨다.
    ROCKS_PROPERTY() ObjectRefArray<AnimationClip> clips;
    ROCKS_PROPERTY() ObjectRefArray<AnimationBlend> blends;
    ROCKS_PROPERTY() ObjectRefArray<FloatCurveAsset> curves;
    // 이 그래프가 부르는 그래프다. 여기에서 다시 부르는 것은 그 그래프의 graphs에 있다.
    ROCKS_PROPERTY() ObjectRefArray<AnimationGraph> graphs;
    // 다른 모듈의 노드가 쓰는 에셋이다(AnimationNodeType::assetFields).
    ROCKS_PROPERTY() ObjectRefArray<Asset> nodeAssets;
};

// graph의 프로그램과 참조한 에셋에서 out을 만든다. 컴포넌트의 로더가 부르고, 같은 그래프를 쓰는
// 캐릭터는 그 자료를 함께 쓴다. 불린 그래프의 자료도 끝까지 읽는다.
//
// 사용 예(에셋 범위 안):
//   AnimationGraphData data(allocator);
//   if (auto read = ReadAnimationGraphData(registry, access, graph, data); !read) { return read; }
//
// 오류: 프로그램이 비어 있음 NotReady, 에셋이 프로그램과 맞지 않음(참조 배열, 스켈레톤, 가산 종류)
// InvalidArgument, 스켈레톤이나 참조한 에셋이 없음 NotFound, LoadAnimationProgram과
// ReadAnimationBlendData의 오류, 클립의 재생 데이터를 읽지 못하면 그 오류(에디터 패키지의 클립도
// 여기에 걸린다), 다른 모듈의 에셋을 읽지 못하면 그 모듈의 오류(그 타입을 쓰는 노드가 등록되어 있지
// 않으면 NotFound), 그래프가 자기를 다시 부르거나 AnimationMaxCallDepth보다 깊이 부름 CorruptData,
// 참조와 할당의 오류. 고칠 수 있는 까닭은 로그로 남긴다. 실패하면 out은 그대로다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONGRAPH_API Result<void>
ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationGraph& graph, AnimationGraphData& out,
                       const AnimationNodeRegistry& nodes = EngineAnimationNodes()) noexcept;

} // namespace rocks
