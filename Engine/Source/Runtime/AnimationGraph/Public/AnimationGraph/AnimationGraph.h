#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRefArray.h>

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
ROCKS_CLASS()
class ROCKS_ANIMATIONGRAPH_API AnimationGraph final : public Asset {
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
#endif

    // --- 문서에서 나온 것. 손으로 고치지 않는다 ---

    // 프로그램의 바이트다. 컴파일하지 않았거나 실패했으면 비어 있다.
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> program;
    // 노드가 쓰는 에셋이다. id 순이고 겹치지 않는다. 프로그램이 번호로 가리킨다.
    ROCKS_PROPERTY() ObjectRefArray<AnimationClip> clips;
    ROCKS_PROPERTY() ObjectRefArray<AnimationBlend> blends;
    ROCKS_PROPERTY() ObjectRefArray<FloatCurveAsset> curves;

private:
    friend ROCKS_ANIMATIONGRAPH_API Result<SharedPtr<const AnimationGraphData>>
    ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const AnimationGraph& graph,
                           const AnimationNodeRegistry& nodes) noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // 마지막으로 만든 재생 자료와 그것을 만든 바이트, 등록표다. 바뀐 것이 없으면 다시 쓴다.
    ROCKS_NATIVE() mutable SharedPtr<const AnimationGraphData> data_;
    ROCKS_NATIVE() mutable Array<uint8> dataProgram_;
    ROCKS_NATIVE() mutable const AnimationNodeRegistry* dataNodes_ = nullptr;
    ROCKS_NATIVE() mutable uint64 dataRevision_ = 0;
};

// graph의 프로그램과 참조한 에셋에서 재생 자료를 만든다. 캐릭터가 그래프를 시작할 때 부른다. 앞에
// 만든 뒤로 바뀐 것이 없으면 그것을 돌려주므로 캐릭터끼리 자료를 함께 쓴다.
//
// 사용 예(에셋 범위 안):
//   auto data = ReadAnimationGraphData(registry, access, graph);
//   if (!data) { return Result<void>::Failure(data.Error()); }
//   evaluator.Initialize(data.Value());
//
// 오류: 프로그램이 비어 있음 NotReady, 참조 배열이 프로그램과 다름 InvalidArgument, 참조한 에셋이
// 없음 NotFound, LoadAnimationProgram의 오류, 참조와 할당의 오류. 실패하면 앞에 만든 자료를 비운다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONGRAPH_API Result<SharedPtr<const AnimationGraphData>>
ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationGraph& graph,
                       const AnimationNodeRegistry& nodes = EngineAnimationNodes()) noexcept;

} // namespace rocks
