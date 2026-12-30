#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class EnvQueryInstance;
struct EnvQueryContextData;

// context 값을 내는 실행 객체다(UE UEnvQueryContext::ProvideContext —
// Docs/Design/AiRuntime 11.5절). EnvQueryManager가 형식마다 하나를 만들어 갖는다(UE 지역 context
// 객체). context 설정 값은 이 객체가 갖는다.
//
// 사용 예:
//   class MyPlayerContextRuntime final : public EnvQueryRuntimeContext {
//       void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept
//           override { (void)EnvQueryItemTypeActor::SetContextHelper(out, FindPlayer(query)); }
//   };
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API EnvQueryRuntimeContext {
public:
    virtual ~EnvQueryRuntimeContext() = default;

    // 질의를 위한 값을 out에 채운다(UE ProvideContext — 값이 없으면 비워 둔다). out은 빈 자료로
    // 온다.
    virtual void ProvideContext(EnvQueryInstance& query,
                                EnvQueryContextData& out) const noexcept = 0;
};

// context 형식 하나의 실행 객체를 만드는 함수다(RegisterEnvQueryContext로 넣는다). 오류: 할당 실패.
using EnvQueryContextFactory =
    Result<UniquePtr<EnvQueryRuntimeContext>> (*)(Allocator& allocator) noexcept;

} // namespace rocks
