#include <UiFramework/Assets/UiAssetResolver.h>

#include <Core/Move.h>
#include <Platform/Fatal.h>

namespace rocks::ui {

UiAssetLease::UiAssetLease(UiAssetResolver& resolver, WeakPtr<UiAssetResolverLifetime> lifetime,
                           UiAssetKey key) noexcept
    : resolver_(&resolver), lifetime_(Move(lifetime)), key_(key) {
}

UiAssetLease::~UiAssetLease() noexcept {
    Release();
}

UiAssetLease::UiAssetLease(UiAssetLease&& other) noexcept
    : resolver_(other.resolver_), lifetime_(Move(other.lifetime_)), key_(other.key_) {
    other.resolver_ = nullptr;
    other.key_ = {};
}

UiAssetLease& UiAssetLease::operator=(UiAssetLease&& other) noexcept {
    if (this != &other) {
        Release();
        resolver_ = other.resolver_;
        lifetime_ = Move(other.lifetime_);
        key_ = other.key_;
        other.resolver_ = nullptr;
        other.key_ = {};
    }

    return *this;
}

bool UiAssetLease::IsResolverAlive() const noexcept {
    return resolver_ && !lifetime_.IsExpired();
}

UiAssetState UiAssetLease::Find() const noexcept {
    UiAssetState state;
    state.status = UiAssetStatus::Failed;
    if (!resolver_) {
        state.error = ErrorCode::NotFound;
        return state;
    }

    if (lifetime_.IsExpired()) {
        state.error = ErrorCode::Destroyed;
        return state;
    }

    return resolver_->Find(key_);
}

void UiAssetLease::Release() noexcept {
    if (!resolver_) {
        return;
    }

    // 해석기가 먼저 부서졌거나 Shutdown했으면 무동작이다(41.16절 2항).
    UiAssetResolver* resolver = resolver_;
    const UiAssetKey key = key_;
    const bool alive = !lifetime_.IsExpired();
    resolver_ = nullptr;
    key_ = {};
    lifetime_.Reset();
    if (alive) {
        resolver->OnRelease(key);
    }
}

UiAssetResolver::UiAssetResolver(Allocator& allocator) noexcept : allocator_(&allocator) {
}

UiAssetResolver::~UiAssetResolver() noexcept {
    // 붙은 Application이 남았으면 다음 프레임이 부서진 해석기를 부른다 — 해제 후 사용 대신 멈춘다
    // (41.16절 4항 계약 위반).
    if (attachedHosts_ != 0) {
        platform::Fatal("A UI asset resolver was destroyed while Applications still use it; "
                        "detach it with SetAssetResolver(nullptr) first");
    }

    // 구현이 ShutdownLifetime을 빠뜨려도 남은 lease가 부서진 객체를 부르지 않게 한다.
    lifetime_.Reset();
}

Result<UiAssetLease> UiAssetResolver::Acquire(UiAssetKey key) noexcept {
    if (key.IsNull()) {
        return Result<UiAssetLease>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<UiAssetLease>::Failure(ErrorCode::Destroyed);
    }

    if (!lifetime_) {
        auto made = SharedPtr<UiAssetResolverLifetime>::TryMake(*allocator_);
        if (!made) {
            return Result<UiAssetLease>::Failure(made.Error());
        }

        lifetime_ = Move(made.Value());
    }

    if (auto acquired = OnAcquire(key); !acquired) {
        return Result<UiAssetLease>::Failure(acquired.Error());
    }

    return Result<UiAssetLease>::Success(
        UiAssetLease(*this, WeakPtr<UiAssetResolverLifetime>(lifetime_), key));
}

void UiAssetResolver::ShutdownLifetime() noexcept {
    shutDown_ = true;
    lifetime_.Reset();
}

} // namespace rocks::ui
