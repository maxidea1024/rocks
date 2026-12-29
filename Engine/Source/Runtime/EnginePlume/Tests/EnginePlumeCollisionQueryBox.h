#pragma once

#include <Collision/BodyMaterial.h>
#include <Core/Memory/Allocator.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Primitives/BoxComponent.h>

// CollisionQuery 포트 시험의 상자다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절). SetFallbackMaterial로 정한 재질을 기본 재질 대신
// 쓰고 (FallbackBodyMaterial — 재질 에셋·해석 접점 없이 마찰·반발·표면을 정한다), complexOnly면
// 형상이 complex 질의에만 맞는다(단순 질의 역할을 끈다 — 메시 complex 충돌 대신).
namespace rocks::engine_plume_collision_test {

class CollisionQueryBox final : public BoxComponent {
    ROCKS_NATIVE_TYPE(CollisionQueryBox, BoxComponent, 0x2c9e47b1d5a08f63ull, 0x8b13f6e0a47d29c5ull)

public:
    explicit CollisionQueryBox(Allocator& allocator) noexcept : BoxComponent(allocator) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        auto built = BoxComponent::BuildBodyGeometry(geometry);
        if (!built || !complexOnly || geometry.IsEmpty()) {
            return built;
        }

        BodyShapeElement element = geometry.View()[0];
        element.simpleQuery = false;
        geometry.Clear();
        return geometry.Add(element);
    }

    // 기본 재질 대신 쓸 재질을 정한다(UE BodySetup 재질 자리 — 실효 재질을 다시 정해 body가 있으면
    // 반영한다).
    void SetFallbackMaterial(const BodyMaterial& value) noexcept {
        material_ = value;
        RefreshBodyMaterial();
    }

    // 등록 전에 정한다(바꾼 뒤 다시 등록해야 body 형상에 간다).
    bool complexOnly = false;

protected:
    BodyMaterial FallbackBodyMaterial() const noexcept override {
        return material_;
    }

private:
    BodyMaterial material_;
};

} // namespace rocks::engine_plume_collision_test
