#pragma once

#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/AssetId.h>

// 에셋을 그래프에 놓는 편집이다(Docs/Design/AnimationGraph 27.2절). 판정과 명령만 만든다. 에셋을
// 열거나 스켈레톤과 순환을 보는 일은 부르는 쪽이 한다.
//
// 사용 예:
//   const AnimationGraphAssetContext context{view, layout, nodes, allocator};
//   auto plan = PlanAnimationAssetDrop(context, {.graph = graph, .point = point}, assets);
//   if (plan && plan.Value().action != AnimationAssetDropAction::None) {
//       nodegraph::GraphCommandList commands(allocator);
//       AnimationAssetDropResult result(allocator);
//       auto built = BuildAnimationAssetDrop(context, plan.Value(), assets, ids, commands, result);
//       ... 실행하고 result.nodes를 고른다 ...
//   }
//
// 스레드: 문서의 소유 스레드.
namespace rocks {

class AnimationDocumentNodeRegistry;
struct AnimationGraphSignature;

enum class AnimationDroppedKind : uint8 {
    Clip,
    Blend,
    // 메시 공간 가산 블렌드다. Apply Additive와 함께 놓는다(UE Aim Offset).
    MeshAdditiveBlend,
    Graph,
    // 다른 모듈의 노드만 쓰는 에셋이다. 새 노드가 되지 않고, 그 칸이 있는 노드의 에셋만 바꾼다.
    Other
};

// 놓는 에셋 하나다. 가리키는 것은 호출 동안 산다.
struct AnimationDroppedAsset {
    AnimationDroppedKind kind = AnimationDroppedKind::Clip;
    AssetId asset{};
    // 에셋의 타입이다. 다른 모듈의 노드의 칸과 견준다.
    TypeId type{};
    // 상태와 부르는 노드의 이름이 된다. 노드에 쓸 수 없는 글이면 종류의 기본 이름을 쓴다.
    StringView name{};
    // 새 재생 노드에 옮긴다. 판정에는 쓰지 않는다.
    bool loop = true;
    // Graph면 적용한 서명이다. 꼭 있어야 한다.
    const AnimationGraphSignature* signature = nullptr;
};

struct AnimationGraphAssetContext {
    const nodegraph::GraphReadView& view;
    const nodegraph::GraphDocumentLayout& layout;
    const AnimationDocumentNodeRegistry& nodes;
    Allocator& allocator;
};

// 놓는 자리다. pin과 node가 모두 없으면 빈 곳이다.
struct AnimationAssetDropSpot {
    Guid graph{};
    Vec2 point{};
    Optional<nodegraph::GraphMenuPin> pin{};
    Optional<Guid> node{};
};

enum class AnimationAssetDropAction : uint8 {
    // 놓을 수 없다. block이 까닭이다.
    None,
    // 빈 곳에 노드를 만든다.
    Create,
    // 만들어 pose 입력 핀에 잇는다.
    Connect,
    // target의 에셋을 바꾼다.
    Change,
    // 상태 기계의 빈 곳에 상태를 만든다.
    CreateStates,
    // 비어 있는 상태 안에 만들어 결과에 잇는다.
    FillState
};

enum class AnimationAssetDropBlock : uint8 {
    None,
    // 새 노드가 되지 않는 에셋이다.
    NotPlayable,
    // pose 노드를 둘 수 없는 그래프다.
    NotHere,
    // pose 입력이 아닌 핀이다.
    NotPoseInput,
    // 하나만 받는 자리다.
    OneOnly,
    // 이 종류의 에셋을 쓰지 않는 노드다.
    NodeUsesOther,
    // 상태의 결과에 이 종류의 에셋을 쓰지 않는 것이 이어져 있다.
    StateUsesOther,
    // 이미 그 에셋이다.
    SameAsset
};

struct AnimationAssetDropPlan {
    AnimationAssetDropAction action = AnimationAssetDropAction::None;
    AnimationAssetDropBlock block = AnimationAssetDropBlock::None;
    AnimationAssetDropSpot spot{};
    // Change면 에셋을 바꿀 노드다. 상태에 놓았으면 상태 안의 노드다.
    AnimationGraphMemberNode target{};
    // Change나 SameAsset이면 지금 에셋이다. 고르지 않았으면 null이다.
    AssetId current{};
    // Connect에서 핀이 Apply Additive의 가산 입력이다. 메시 공간 가산 블렌드도 재생 노드 하나만
    // 잇는다.
    bool isAdditiveInput = false;
};

struct AnimationAssetDropResult {
    explicit AnimationAssetDropResult(Allocator& allocator) noexcept : nodes(allocator) {
    }

    // 놓은 그래프에서 고를 노드다: 만든 것 모두, 에셋을 바꾼 노드, 안을 고친 상태.
    Array<Guid> nodes;
    // 부르는 그래프를 바꿔 끊기는 선의 수다.
    uint32 lostConnections = 0;
};

// assets를 spot에 놓으면 할 일이다. 문서만 본다.
//
// 오류: assets가 비었음 InvalidArgument, 그래프나 노드가 없음 NotFound, 속성을 읽을 수 없음, 할당
// 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<AnimationAssetDropPlan>
PlanAnimationAssetDrop(const AnimationGraphAssetContext& context,
                       const AnimationAssetDropSpot& spot,
                       Span<const AnimationDroppedAsset> assets) noexcept;

// plan의 일을 하는 명령을 out 끝에 더한다. plan은 같은 문서와 assets로 만든 것이다. 여럿이면 놓은
// 자리부터 아래로 늘어놓는다. 핀에 이어져 있던 선은 새 노드의 맞는 입력으로 옮긴다.
//
// 오류: plan이 None이거나 Graph인데 signature가 없음 InvalidArgument, 노드의 종류가 등록되지 않음
// NotFound, 속성을 읽을 수 없음, 핀이 너무 많음 CapacityExceeded, ids와 할당의 오류. 실패하면 out에
// 쓰다 만 명령이 남는다(부르는 쪽이 버린다).
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> BuildAnimationAssetDrop(
    const AnimationGraphAssetContext& context, const AnimationAssetDropPlan& plan,
    Span<const AnimationDroppedAsset> assets, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out, AnimationAssetDropResult& result) noexcept;

} // namespace rocks
