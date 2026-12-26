#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks {

class GameplayDebuggerCatalog;
class HostServices;

// 모듈이 자기 디버거 항목을 올리고 내리는 도우미다(Docs/Design/GameplayDebugger 1.3절). 소멸자도
// 내린다. 스레드: 모듈 로더 스레드 전용이다.
//
// 사용 예(모듈의 수명 객체):
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       static const GameplayDebuggerCategoryType types[] = {
//           MakeGameplayDebuggerCategoryType<HealthCategory>("Health")};
//       return debugger_.Offer(context.Services(), "Health",
//                              Span<const GameplayDebuggerCategoryType>(types));
//   }
//   void Shutdown() noexcept override { debugger_.Withdraw(); }
//   GameplayDebuggerCategoryOffer debugger_;
class ROCKS_GAMEPLAYDEBUGGER_API GameplayDebuggerCategoryOffer {
public:
    GameplayDebuggerCategoryOffer() noexcept = default;
    ~GameplayDebuggerCategoryOffer();

    GameplayDebuggerCategoryOffer(const GameplayDebuggerCategoryOffer&) = delete;
    GameplayDebuggerCategoryOffer& operator=(const GameplayDebuggerCategoryOffer&) = delete;

    // owner(모듈 이름)의 항목을 올린다. types는 정적 수명이어야 한다. 오류: 이미 올림
    // (AlreadyExists), 목록 서비스가 없음(NotFound — GameplayDebugger 모듈에 의존하면 없을 수
    // 없다), 그 밖은 GameplayDebuggerCatalog::Add와 같다.
    Result<void> Offer(HostServices& services, StringView owner,
                       Span<const GameplayDebuggerCategoryType> types) noexcept;
    void Withdraw() noexcept;

private:
    GameplayDebuggerCatalog* catalog_ = nullptr;
    Span<const GameplayDebuggerCategoryType> types_;
};

} // namespace rocks
