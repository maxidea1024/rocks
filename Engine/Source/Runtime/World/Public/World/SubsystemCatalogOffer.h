#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/SubsystemCatalog.h>

namespace rocks {

// 모듈 수명 객체가 자기 Subsystem 설명을 catalog에 올리고 내리는 도우미다(Docs/Design/
// EngineRuntime 40장 ERD135). Startup에서 Offer, Shutdown에서 Withdraw를 부른다(소멸자도
// Withdraw한다). catalog는 호출자가 ModuleStartContext::Services()에서 찾아 넘긴다 — World 공개
// 헤더가 ModuleLoader에 의존하지 않게 한다.
//
// 사용 예:
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       static const WorldSubsystemType types[] = {PhysicsWorldSubsystem::Type()};
//       return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Physics",
//                           Span<const WorldSubsystemType>(types));
//   }
//   void Shutdown() noexcept override { offer_.Withdraw(); }
//   SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
//
// 오류: catalog가 null이면 Error 로그와 NotFound다(catalog 소유 모듈에 의존하므로 계약 위반 —
// 시작 순서상 먼저 시작해 있어야 한다). 그 밖은 SubsystemCatalog::Add의 오류다.
// 스레드: 모듈 로더 스레드 전용이다.
template <class Catalog>
class SubsystemCatalogOffer {
public:
    using Type = typename Catalog::Type;

    SubsystemCatalogOffer() noexcept = default;

    ~SubsystemCatalogOffer() {
        Withdraw();
    }

    SubsystemCatalogOffer(const SubsystemCatalogOffer&) = delete;
    SubsystemCatalogOffer& operator=(const SubsystemCatalogOffer&) = delete;

    // owner(모듈 이름)의 types를 catalog에 올린다. 이미 올렸으면 Error 로그와 InvalidArgument다.
    Result<void> Offer(Catalog* catalog, StringView owner, Span<const Type> types) noexcept {
        if (catalog_ != nullptr) {
            Log::Error(
                LogSubsystemCatalog,
                "Module {Owner} offers its {Kind} subsystems twice (withdraw the first offer "
                "first)",
                owner, Catalog::KindName);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (catalog == nullptr) {
            Log::Error(LogSubsystemCatalog,
                       "Module {Owner} found no {Kind} subsystem catalog host service to offer "
                       "its subsystems in",
                       owner, Catalog::KindName);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto added = catalog->Add(owner, types);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        catalog_ = catalog;
        token_ = added.Value();
        return Result<void>::Success();
    }

    // 올린 설명을 뺀다(올리지 않았으면 아무것도 하지 않는다).
    void Withdraw() noexcept {
        if (catalog_ != nullptr) {
            catalog_->Remove(token_);
            catalog_ = nullptr;
            token_ = {};
        }
    }

private:
    Catalog* catalog_ = nullptr;
    SubsystemCatalogToken token_;
};

} // namespace rocks
