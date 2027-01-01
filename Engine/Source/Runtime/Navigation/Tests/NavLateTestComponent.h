#pragma once

// 충돌 형상이 늦게 오는 시험 컴포넌트다(Docs/Design/Navigation 15.8절). 메시 읽기나 비동기 쿠킹
// 대신 시험이 형상이 오는 때를 정한다. 넣는 .cpp가 World 타입의 생성 헤더를 먼저 넣는다.
#include <Core/Optional.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::test::nav_late {

// 상자 하나를 내는 컴포넌트다. 기다리는 동안에는 형상이 없다.
class NavLateComponent final : public PrimitiveComponent {
    ROCKS_NATIVE_TYPE(NavLateComponent, PrimitiveComponent, 0x6e61766c61746531ull,
                      0x9c27e05b4fd1a863ull)

public:
    explicit NavLateComponent(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
        SetCanEverAffectNavigation(true);
    }

    // 등록하기 전에 기다리게 한다.
    void StartWaiting() noexcept {
        waiting_ = true;
    }

    // 반 크기 half인 형상이 왔다. 메시의 도착처럼 두 번 알린다.
    void Arrive(const Vec3d& half) noexcept {
        ArriveNavigationGeometry([&]() noexcept {
            half_ = half;
            waiting_ = false;
            NotifyNavigationDataChanged();
            NotifyNavigationDataChanged();
        });
    }

    // 온 형상을 편집으로 바꾼다. 0이면 메시 칸을 비운 것과 같다.
    void SetHalf(const Vec3d& half) noexcept {
        half_ = half;
        NotifyNavigationDataChanged();
    }

    // 등록하기 전에 부른다. 형상을 컴포넌트 자리의 인스턴스 하나로 낸다.
    void UseInstances() noexcept {
        instanced_ = true;
    }

    // at(월드)에 인스턴스를 하나 더한다.
    void AddInstance(const Vec3d& at) noexcept {
        const Transform added(Quatd::Identity(), at, Vec3d::One());
        other_.Emplace(added);
        NotifyNavigationInstancesChanged(Span<const Transform>(&added, 1));
    }

    // 읽지 못했다. 정적 메시처럼 알리지 않는다.
    void Fail() noexcept {
        waiting_ = false;
    }

    // 기다리던 것을 버리고 다른 형상을 기다린다.
    void Replace() noexcept {
        NotifyNavigationGeometryReplaced();
        half_ = Vec3d::Zero();
        waiting_ = true;
    }

    bool IsNavigationGeometryPending() const noexcept override {
        return waiting_;
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        return half_ == Vec3d::Zero() ? Result<void>::Success()
                                      : geometry.Add(BodyShapeElement::Box(half_));
    }

    bool HasNavigationInstances() const noexcept override {
        return instanced_;
    }

    Result<void> AppendNavigationInstances(Array<Transform>& out) const noexcept override {
        if (half_ == Vec3d::Zero()) {
            return Result<void>::Success();
        }

        auto added = out.TryPushBack(Transform(Quatd::Identity(), WorldLocation(), Vec3d::One()));
        if (added && other_.HasValue()) {
            added = out.TryPushBack(other_.Value());
        }

        return added;
    }

private:
    Vec3d half_ = Vec3d::Zero();
    Optional<Transform> other_;
    bool instanced_ = false;
    bool waiting_ = false;
};

} // namespace rocks::test::nav_late
