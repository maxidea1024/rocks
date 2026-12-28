#pragma once

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/RegisteredAnimationNode.h>
#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// 애니메이션 그래프의 노드 종류 등록표다(Docs/Design/AnimationGraph 13.3절). 프로그램의 로드와
// 도구가 이 표 하나를 읽는다.
//
// 게임 모듈은 시작할 때 EngineAnimationNodes()에 노드를 등록하고, 내릴 때 해제한다. 그 노드를 쓰는
// 그래프 자료가 남아 있으면 자료가 쥔 lease가 모듈을 붙잡는다.
//
// 스레드: 등록, 해제, 조회는 게임 스레드에서 한다. 쿠킹 중에는 등록을 바꾸지 않으므로 쿠킹 작업은
// 여러 스레드에서 조회해도 된다.
class ROCKS_ANIMATIONGRAPH_API AnimationNodeRegistry {
public:
    // 키의 길이 상한(byte)이다.
    static constexpr usize MaxKeyBytes = 128;
    // 설정, 공유 자료, 상태의 정렬과 크기의 상한이다.
    static constexpr uint32 MaxNodeDataAlign = 16;
    static constexpr uint32 MaxNodeDataBytes = 1048576;

    explicit AnimationNodeRegistry(Allocator& allocator) noexcept : nodes_(allocator) {
    }

    AnimationNodeRegistry(const AnimationNodeRegistry&) = delete;
    AnimationNodeRegistry& operator=(const AnimationNodeRegistry&) = delete;

    // Value나 Pose 노드를 등록한다. 돌려준 번호로 해제한다.
    //
    // 오류: 서술이 규칙에 맞지 않음 InvalidArgument(키의 글자와 길이, 버전 0, 1보다 큰 버전인데
    // migrate가 없음, 핀의 key가 비었거나 겹침, 종류에 맞지 않는 핀이나 함수, 설정이나 상태의
    // 크기와 함수가 어긋남, 에셋 칸이 속성에 없거나 덜 채워졌거나 같은
    // 타입의 다른 칸과 read가 다름, 정렬이나 크기가 상한을 넘음, 상태가
    // 있는 값 노드를 조건에 둘 수 있음), 다른 종류 Unsupported, 같은 키가 이미 있음(대소문자 무시)
    // AlreadyExists, 할당 실패. 실패하면 표는 그대로다.
    Result<uint64> Register(const AnimationNodeType& type, ModuleLease lease) noexcept;

    // 등록을 푼다. 오류: 없는 번호 NotFound.
    Result<void> Unregister(uint64 id) noexcept;

    // 키가 같은 노드다(대소문자 구별). 없으면 nullptr이다. 다음 등록이나 해제까지 유효하다.
    const RegisteredAnimationNode* Find(StringView key) const noexcept;

    // assetType을 고르는 칸이다. 에셋을 읽는 함수를 찾을 때 쓴다. 여러 칸이면 처음 것이고, read는
    // 모두 같다. 없으면 nullptr이다. 다음 등록이나 해제까지 유효하다.
    const AnimationNodeAssetField* FindAssetField(TypeId assetType) const noexcept;

    // 등록한 순서다. 다음 등록이나 해제까지 유효하다.
    Span<const RegisteredAnimationNode> Nodes() const noexcept {
        return nodes_.View();
    }

    // 등록이나 해제가 성공할 때마다 오른다. 표에서 만든 것을 다시 만들어야 하는지 알 때 쓴다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    friend ROCKS_ANIMATIONGRAPH_API Result<void>
    RegisterBuiltInAnimationNodes(AnimationNodeRegistry& registry) noexcept;

    Result<uint64> Add(const AnimationNodeType& type, ModuleLease lease) noexcept;

    Array<RegisteredAnimationNode> nodes_;
    uint64 nextId_ = 1;
    uint64 revision_ = 0;
};

// 엔진의 노드를 registry에 등록한다. 이미 있으면 아무것도 하지 않는다. 시험이 자기 등록표를 만들 때
// 부른다. 오류: 할당 실패. 실패하면 이번에 더한 것을 되돌린다.
ROCKS_ANIMATIONGRAPH_API Result<void>
RegisterBuiltInAnimationNodes(AnimationNodeRegistry& registry) noexcept;

// 프로세스가 함께 쓰는 등록표다. 처음 부를 때 만들고 엔진의 노드를 등록한다. 게임 모듈의 시작
// 함수와 쿠킹 도구가 엔진 객체 없이 쓴다.
ROCKS_ANIMATIONGRAPH_API AnimationNodeRegistry& EngineAnimationNodes() noexcept;

// type의 핀을 모두 모은다: 고정 핀, 그 뒤에 propertyBytes(속성 Record, 비어 있으면 모두 기본값)에서
// 나온 핀이다. pins는 먼저 비운다.
//
// 오류: 속성을 읽지 못하면 그 오류, 핀이 규칙에 맞지 않으면 InvalidArgument, 할당 실패.
ROCKS_ANIMATIONGRAPH_API Result<void> CollectAnimationNodePins(const AnimationNodeType& type,
                                                               Span<const uint8> propertyBytes,
                                                               Allocator& allocator,
                                                               AnimationNodePinList& pins) noexcept;

// type이 에셋을 가리킬 수 있는지다.
constexpr bool HasAnimationReferences(const AnimationNodeType& type) noexcept {
    return type.collectReferences != nullptr || !type.assetFields.IsEmpty();
}

// 속성이 가리키는 에셋을 references에 모두 알린다: collectReferences의 것, 그 뒤에 assetFields의
// 것이다. properties는 type의 속성을 연 것이다. 오류: 필드를 읽지 못함, 할당 실패.
ROCKS_ANIMATIONGRAPH_API Result<void>
CollectAnimationNodeReferences(const AnimationNodeType& type,
                               nodegraph::NodePropertyReader& properties,
                               AnimationReferenceSink& references) noexcept;

// 노드의 자세 규칙이다. Pose는 서술의 poseRule이고, 저장과 읽기와 상태 기계는 입력과 같고, 출력은
// 보통 자세만 받는다. 다른 종류에는 뜻이 없다. 전이 그래프의 두 pose 노드는 입력이 없고 상태 기계의
// 상태들을 따른다.
constexpr AnimationPoseRule AnimationNodePoseRule(const AnimationNodeType& type) noexcept {
    if (type.kind == AnimationNodeKind::Pose) {
        return type.poseRule;
    }

    // 그래프 사이에는 보통 자세만 오간다.
    const bool takesPosesOnly = type.kind == AnimationNodeKind::Output ||
                                type.kind == AnimationNodeKind::InputPose ||
                                type.kind == AnimationNodeKind::CallGraph;
    return takesPosesOnly ? AnimationPoseRule::Pose : AnimationPoseRule::SameAsInputs;
}

// 속성 Record를 연다. 지금 버전만 받는다. 버전이 다르면 Unsupported다. bytes가 비어 있으면 모두
// 기본값이다. type.properties가 있어야 한다.
ROCKS_ANIMATIONGRAPH_API Result<nodegraph::NodePropertyReader>
OpenAnimationNodeProperties(const AnimationNodeType& type, Span<const uint8> bytes,
                            Allocator& allocator) noexcept;

} // namespace rocks
