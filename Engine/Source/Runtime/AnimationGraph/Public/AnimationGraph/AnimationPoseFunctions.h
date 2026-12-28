#pragma once

#include <AnimationGraph/AnimationDebugVisitor.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Traits.h>
#include <Core/TypeKey.h>

// pose 노드가 하는 일의 표다(Docs/Design/AnimationGraph 14.3절).
namespace rocks {

class AnimationBindContext;
class AnimationEvaluateContext;
class AnimationGraphBinding;
class AnimationUpdateContext;
struct AnimationInertialRequest;

// 노드 하나가 읽는 것이다. 여러 캐릭터가 함께 쓰므로 바꾸지 않는다.
struct AnimationPoseNodeData {
    // 프로그램에 든 설정이다. 설정이 없는 노드면 nullptr이다.
    const void* settings = nullptr;
    // 연결이 만든 공유 자료다. 없는 노드면 nullptr이다.
    const void* shared = nullptr;
};

// pose 노드의 함수다. 손으로 채우지 않고 AnimationPoseFunctionsOf로 만든다.
//
// 스레드: 캐릭터마다 다른 스레드에서 부른다. 전역 상태를 바꾸지 않는다.
struct AnimationPoseFunctions {
    // 함수가 받을 설정의 크기다. 0이 아니면 노드 종류의 settingsSize, settingsAlign과 같아야 한다.
    uint32 settingsSize = 0;
    uint32 settingsAlign = 1;

    // 공유 자료의 크기다. 0이면 bind와 unbind가 없다.
    uint32 sharedSize = 0;
    uint32 sharedAlign = 1;
    // shared(sharedSize byte의 빈 메모리)에 공유 자료를 만든다. 실패하면 만들던 것을 스스로 지운다.
    Result<void> (*bind)(AnimationBindContext& context, const void* settings, Allocator& allocator,
                         void* shared) noexcept = nullptr;
    void (*unbind)(void* shared) noexcept = nullptr;

    // 상태의 크기다. 0이면 create, destroy, reset이 없다.
    uint32 stateSize = 0;
    uint32 stateAlign = 1;
    // state(stateSize byte의 빈 메모리)에 상태를 만들고, 메시에 맞춘 자리를 모두 잡는다. 실패하면
    // 만들던 것을 스스로 지운다.
    Result<void> (*create)(const AnimationGraphBinding& binding, AnimationPoseNodeData data,
                           Allocator& allocator, void* state) noexcept = nullptr;
    void (*destroy)(void* state) noexcept = nullptr;
    // 처음 상태로 되돌린다. 할당하지 않는다.
    void (*reset)(AnimationPoseNodeData data, void* state) noexcept = nullptr;

    // 입력의 가중을 정하고 진행할 재생을 적는다. 오류: 할당 실패만.
    Result<void> (*update)(AnimationUpdateContext& context, AnimationPoseNodeData data,
                           void* state) noexcept = nullptr;
    // 자세와 커브를 만든다. 같은 갱신에서 두 번 불러도 결과가 같다. 오류: 할당 실패만.
    Result<void> (*evaluate)(AnimationEvaluateContext& context, AnimationPoseNodeData data,
                             void* state) noexcept = nullptr;

    // 아래의 노드가 부탁한 관성 블렌드를 받는다(AnimationUpdateContext::RequestInertialBlend).
    // 있으면 요청이 이 노드에서 멈춘다. 자기 갱신이 끝난 뒤, 평가하기 전에 불린다. 오류: 할당
    // 실패만.
    Result<void> (*requestInertialBlend)(const AnimationInertialRequest& request,
                                         void* state) noexcept = nullptr;
    // 이 설정의 노드가 관성 블렌드를 부탁할 수 있는지다. 없으면 부탁하지 않는 노드다.
    bool (*makesInertialRequests)(const void* settings) noexcept = nullptr;
    // 이 설정의 노드가 하는 재생을 상태의 남은 시간에 세는지다(16.8절).
    // AnimationUpdateContext::Play를 부르는 노드에는 꼭 있다.
    bool (*countsForRemainingTime)(const void* settings) noexcept = nullptr;

    // 상태를 보이는 타입의 키와, 상태를 그 타입으로 만들어 receive에 주는 함수다
    // (AnimationGraphInstance::ForEachDebugView). 보이지 않는 노드에는 둘 다 없다.
    const void* (*debugKey)() noexcept = nullptr;
    void (*describe)(const void* state, void* user,
                     AnimationDebugReceiver receive) noexcept = nullptr;
};

namespace animation_pose_detail {

template <typename Node>
concept HasSettings = requires { typename Node::Settings; };

template <typename Node>
concept HasShared = requires { typename Node::Shared; };

template <typename Node>
concept HasCreate = requires { &Node::Create; };

template <typename Node>
concept TakesInertialRequests = requires { &Node::RequestInertialBlend; };

template <typename Node>
concept MakesInertialRequests = requires { &Node::MakesInertialRequests; };

template <typename Node>
concept CountsForRemainingTime = requires { &Node::CountsForRemainingTime; };

template <typename Node>
concept HasDebugView = requires { &Node::Describe; };

// fn을 노드가 가진 설정과 공유 자료로 부른다.
template <typename Node, typename Fn>
auto WithNodeData(const AnimationPoseNodeData& data, Fn&& fn) noexcept {
    if constexpr (HasSettings<Node> && HasShared<Node>) {
        return fn(*static_cast<const typename Node::Settings*>(data.settings),
                  *static_cast<const typename Node::Shared*>(data.shared));
    } else if constexpr (HasSettings<Node>) {
        return fn(*static_cast<const typename Node::Settings*>(data.settings));
    } else {
        static_assert(!HasShared<Node>, "Shared data is made from the settings of the node");
        return fn();
    }
}

template <typename T>
void DestroyNodeData(T* data) noexcept {
    if constexpr (!IsTriviallyDestructibleV<T>) {
        DestroyAt(data);
    }
}

template <typename Node>
struct SharedFunctions {
    using Shared = typename Node::Shared;
    using Settings = typename Node::Settings;

    static Result<void> Bind(AnimationBindContext& context, const void* settings,
                             Allocator& allocator, void* shared) noexcept {
        Shared* made = InitializeAt<Shared>(shared, allocator);
        auto bound = made->Bind(context, *static_cast<const Settings*>(settings));
        if (!bound) {
            DestroyNodeData(made);
        }

        return bound;
    }

    static void Unbind(void* shared) noexcept {
        DestroyNodeData(static_cast<Shared*>(shared));
    }
};

template <typename Node>
struct StateFunctions {
    static Result<void> Create(const AnimationGraphBinding& binding, AnimationPoseNodeData data,
                               Allocator& allocator, void* state) noexcept {
        Node* node = InitializeAt<Node>(state, allocator);
        if constexpr (HasCreate<Node>) {
            auto created = WithNodeData<Node>(data, [&](const auto&... values) noexcept {
                return node->Create(binding, values...);
            });
            if (!created) {
                DestroyNodeData(node);
                return created;
            }
        }

        Reset(data, state);
        return Result<void>::Success();
    }

    static void Destroy(void* state) noexcept {
        DestroyNodeData(static_cast<Node*>(state));
    }

    static void Reset(AnimationPoseNodeData, void* state) noexcept {
        static_cast<Node*>(state)->Reset();
    }
};

template <typename Node>
struct FrameFunctions {
    static Result<void> Update(AnimationUpdateContext& context, AnimationPoseNodeData data,
                               void* state) noexcept {
        return WithNodeData<Node>(data, [&](const auto&... values) noexcept {
            if constexpr (IsEmptyV<Node>) {
                return Node().Update(context, values...);
            } else {
                return static_cast<Node*>(state)->Update(context, values...);
            }
        });
    }

    static Result<void> Evaluate(AnimationEvaluateContext& context, AnimationPoseNodeData data,
                                 void* state) noexcept {
        return WithNodeData<Node>(data, [&](const auto&... values) noexcept {
            if constexpr (IsEmptyV<Node>) {
                return Node().Evaluate(context, values...);
            } else {
                return static_cast<Node*>(state)->Evaluate(context, values...);
            }
        });
    }
};

template <typename Node>
struct InertialFunctions {
    static Result<void> Request(const AnimationInertialRequest& request, void* state) noexcept {
        return static_cast<Node*>(state)->RequestInertialBlend(request);
    }

    static bool Makes(const void* settings) noexcept {
        return Node::MakesInertialRequests(*static_cast<const typename Node::Settings*>(settings));
    }
};

template <typename Node>
struct RemainingTimeFunctions {
    static bool Counts(const void* settings) noexcept {
        return Node::CountsForRemainingTime(*static_cast<const typename Node::Settings*>(settings));
    }
};

template <typename Node>
struct DebugFunctions {
    using View = decltype(static_cast<const Node*>(nullptr)->Describe());

    static void Describe(const void* state, void* user, AnimationDebugReceiver receive) noexcept {
        const View view = static_cast<const Node*>(state)->Describe();
        receive(user, &view);
    }
};

} // namespace animation_pose_detail

// 클래스 하나에서 함수 표를 만든다. Node는 노드의 상태 그 자체다.
//
// Node가 갖는 것:
//   using Settings = …;                설정이 있으면. readSettings가 만드는 타입이다
//   using Shared = …;                  공유 자료가 있으면. 생성자(Allocator&)와
//                                      Result<void> Bind(AnimationBindContext&, const Settings&)
//   Node(Allocator&)                   멤버가 있으면
//   Result<void> Create(const AnimationGraphBinding&, …)   자리를 미리 잡을 것이 있으면
//   void Reset()                       멤버가 있으면. 처음 상태로 되돌린다. 할당하지 않는다
//   Result<void> Update(AnimationUpdateContext&, …)
//   Result<void> Evaluate(AnimationEvaluateContext&, …)
//   Result<void> RequestInertialBlend(const AnimationInertialRequest&)   관성 요청을 받으면
//   static bool MakesInertialRequests(const Settings&)                  관성을 부탁하면
//   static bool CountsForRemainingTime(const Settings&)   AnimationUpdateContext::Play를 부르면.
//                                      참이면 상태 기계의 자동 전이가 이 재생의 끝을 기다린다
//   View Describe() const              디버그 표시에 상태를 보이면. 멤버가 있는 노드만 된다. View는
//                                      읽는 쪽이 고르는 타입이고 할당하지 않는다
// …에는 const Settings&와 const Shared&가 있는 것만 차례로 온다. 멤버가 없는 클래스는 상태를 갖지
// 않고, 부를 때마다 새로 만들어 쓴다.
//
// 사용 예(입력을 그대로 넘기는 노드):
//   class PassNode {
//   public:
//       Result<void> Update(AnimationUpdateContext& context) noexcept {
//           context.UpdatePose(0, 1.0f);
//           return Result<void>::Success();
//       }
//
//       Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
//           auto output = context.TakeInput(0);
//           return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
//       }
//   };
//
//   type.kind = AnimationNodeKind::Pose;
//   type.pose = AnimationPoseFunctionsOf<PassNode>();
template <typename Node>
constexpr AnimationPoseFunctions AnimationPoseFunctionsOf() noexcept {
    using namespace animation_pose_detail;
    AnimationPoseFunctions functions;
    if constexpr (HasSettings<Node>) {
        functions.settingsSize = sizeof(typename Node::Settings);
        functions.settingsAlign = alignof(typename Node::Settings);
    }

    if constexpr (HasShared<Node>) {
        functions.sharedSize = sizeof(typename Node::Shared);
        functions.sharedAlign = alignof(typename Node::Shared);
        functions.bind = &SharedFunctions<Node>::Bind;
        functions.unbind = &SharedFunctions<Node>::Unbind;
    }

    if constexpr (!IsEmptyV<Node>) {
        functions.stateSize = sizeof(Node);
        functions.stateAlign = alignof(Node);
        functions.create = &StateFunctions<Node>::Create;
        functions.destroy = &StateFunctions<Node>::Destroy;
        functions.reset = &StateFunctions<Node>::Reset;
    }

    if constexpr (TakesInertialRequests<Node>) {
        static_assert(!IsEmptyV<Node>, "A node that takes inertial requests keeps them");
        functions.requestInertialBlend = &InertialFunctions<Node>::Request;
    }

    if constexpr (MakesInertialRequests<Node>) {
        functions.makesInertialRequests = &InertialFunctions<Node>::Makes;
    }

    if constexpr (CountsForRemainingTime<Node>) {
        functions.countsForRemainingTime = &RemainingTimeFunctions<Node>::Counts;
    }

    if constexpr (HasDebugView<Node>) {
        static_assert(!IsEmptyV<Node>, "A node without state has nothing to describe");
        functions.debugKey = &TypeKeyOf<typename DebugFunctions<Node>::View>;
        functions.describe = &DebugFunctions<Node>::Describe;
    }

    functions.update = &FrameFunctions<Node>::Update;
    functions.evaluate = &FrameFunctions<Node>::Evaluate;
    return functions;
}

} // namespace rocks
