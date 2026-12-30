#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BlackboardComponent;
class BtBuildContext;
struct EnvQueryParametrizedRequest;
class World;
class EnvQueryPreparedRequest;

// 노드 에셋의 매개변수 요청을 실행 값으로 만든다(UE InitForOwnerAndBlackboard — 13.3절). 노드
// template 만들기(CreateRuntimeNode)에서 부른다. 질의가 없으면 Warning 뒤 질의 없는 요청이다.
// 질의 template은 BtBuildContext::AcquireEnvQueryTemplate(묶음 안 질의마다 하나 — 13.4절)이다.
// 매개변수마다 선택자 사본에 ConfigureBlackboardKey를 부른 뒤 key를 푼다(저장되지 않는 filter —
// 13.2절). key를 허용하지 않는데 이름이 있거나 형식 밖 key면 Warning 뒤 값을 쓴다. 오류(앞에 원인
// 로그): template 만들기 오류, 할당 실패.
//
// 사용 예:
//   auto prepared = PrepareEnvQueryRequest(context, eqsRequest);
//   if (!prepared) { return prepared.Error(); }
ROCKS_AI_API Result<EnvQueryPreparedRequest>
PrepareEnvQueryRequest(BtBuildContext& context,
                       const EnvQueryParametrizedRequest& request) noexcept;

// 실행 준비를 마친 질의 요청이다(UE FEQSParametrizedQueryExecutionRequest의 실행 몫 —
// Docs/Design/AiRuntime 13.3절). PrepareEnvQueryRequest가 노드 template 만들기에서 만들고 실행
// 노드가 쥔다(불변 — 묶음 수명). 질의 template·run mode·매개변수 표(풀린 blackboard key 포함)를
// 담는다.
//
// 사용 예(실행 노드 안):
//   const int32 id = request_.Execute(world, querier, owner.Blackboard(), Move(finished));
//   if (id == EnvQueryInvalidId) { return BtNodeResult::Failed; }
//
// 스레드: 만든 뒤 불변이라 어느 스레드에서나 읽는다. Execute는 World의 게임 스레드에서 부른다.
class ROCKS_AI_API EnvQueryPreparedRequest {
public:
    // 매개변수 하나다. key가 InvalidBlackboardKey면 value를 쓴다.
    struct Param {
        Name name;
        AiParamType type = AiParamType::Float;
        float value = 0.0f;
        BlackboardKey key = InvalidBlackboardKey;
        BlackboardKeyKind keyKind = BlackboardKeyKind::Float;
    };

    explicit EnvQueryPreparedRequest(Allocator& allocator) noexcept : params_(allocator) {
    }

    EnvQueryPreparedRequest(EnvQueryPreparedRequest&&) noexcept = default;
    EnvQueryPreparedRequest& operator=(EnvQueryPreparedRequest&&) noexcept = default;
    EnvQueryPreparedRequest(const EnvQueryPreparedRequest&) = delete;
    EnvQueryPreparedRequest& operator=(const EnvQueryPreparedRequest&) = delete;

    // querier로 질의를 시작하고 id를 돌려준다(UE Execute — 13.3절). 질의가 없으면(만들 때 Warning을
    // 남겼다) EnvQueryInvalidId다. key가 있는 매개변수는 blackboard에서 key 종류대로 읽어 매개변수
    // 형식으로 바꾼다(Float ↔ Int — AID68). key가 있는데 blackboard가 null이면 Warning 뒤 값을
    // 쓴다. 매개변수 넣기 할당 실패는 Error 뒤 EnvQueryInvalidId다. 그 밖은
    // EnvQueryRequest::Execute와 같다(manager 없음·주인 없음 Warning).
    int32 Execute(World& world, ObjectHandle querier, const BlackboardComponent* blackboard,
                  EnvQueryFinishedDelegate finished) const noexcept;

    // 질의 template이다(없으면 null).
    const SharedPtr<const EnvQueryTemplate>& Query() const noexcept {
        return query_;
    }

    EnvQueryRunMode RunMode() const noexcept {
        return runMode_;
    }

    Span<const Param> Params() const noexcept {
        return params_.View();
    }

private:
    friend ROCKS_AI_API Result<EnvQueryPreparedRequest>
    PrepareEnvQueryRequest(BtBuildContext& context,
                           const EnvQueryParametrizedRequest& request) noexcept;

    SharedPtr<const EnvQueryTemplate> query_;
    EnvQueryRunMode runMode_ = EnvQueryRunMode::SingleResult;
    Array<Param> params_;
};

} // namespace rocks
