#pragma once

#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Containers/Span.h>
#include <World/Navigation/NavLocation.h>

namespace rocks {

struct EnvQueryContextData;

// 점 item 형식이다(UE UEnvQueryItemType_Point — Docs/Design/AiRuntime 11.4절). 값은 NavLocation이고
// (위치와 navmesh polygon — 투영하지 않은 점은 무효 polygon) 위치는 값 위치다. 점 생성기의 item
// 형식이다.
//
// 사용 예:
//   instance.AddItemData<EnvQueryItemTypePoint>(NavLocation{Vec3d(100.0, 0.0, 0.0)});
//   EnvQueryItemTypePoint::SetContextHelper(contextData, Vec3d(0.0, 0.0, 0.0));
class ROCKS_AI_API EnvQueryItemTypePoint final : public EnvQueryItemTypeVectorBase {
public:
    using ValueType = NavLocation;

    static const EnvQueryItemTypePoint& Get() noexcept;

    static NavLocation Value(const uint8* raw) noexcept;
    static void SetValue(uint8* raw, const NavLocation& value) noexcept;

    // context 자료를 점 하나·여럿으로 채운다(UE SetContextHelper). 오류: 할당 실패(자료는 빈다).
    static Result<void> SetContextHelper(EnvQueryContextData& data, const Vec3d& point) noexcept;
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         Span<const Vec3d> points) noexcept;

    Vec3d ItemLocation(World& world, const uint8* raw) const noexcept override;

private:
    // Get()만 만든다(형식은 주소로 비교한다).
    EnvQueryItemTypePoint() noexcept;
};

} // namespace rocks
