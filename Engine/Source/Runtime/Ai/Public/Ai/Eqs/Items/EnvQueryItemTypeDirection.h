#pragma once

#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Containers/Span.h>

namespace rocks {

struct EnvQueryContextData;

// 방향 item 형식이다(UE UEnvQueryItemType_Direction — Docs/Design/AiRuntime 11.4절). 값은 방향
// 벡터이고 회전은 그 방향을 바라보는 회전(UE Rotation — yaw·pitch, roll 0)이다. 위치는 0이다.
//
// 사용 예:
//   EnvQueryItemTypeDirection::SetContextHelper(contextData, Rotator<double>(0.0, 90.0, 0.0));
class ROCKS_AI_API EnvQueryItemTypeDirection final : public EnvQueryItemTypeVectorBase {
public:
    using ValueType = Vec3d;

    static const EnvQueryItemTypeDirection& Get() noexcept;

    static Vec3d Value(const uint8* raw) noexcept;
    static void SetValue(uint8* raw, const Vec3d& value) noexcept;

    // context 자료를 방향·회전 하나·여럿으로 채운다(회전은 그 Vector() — UE SetContextHelper).
    // 오류: 할당 실패(자료는 빈다).
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         const Vec3d& direction) noexcept;
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         const Rotator<double>& rotation) noexcept;
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         Span<const Vec3d> directions) noexcept;
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         Span<const Rotator<double>> rotations) noexcept;

    Rotator<double> ItemRotation(World& world, const uint8* raw) const noexcept override;

    // "(P=…,Y=…,R=…)"다(UE).
    Result<void> AppendDescription(World& world, const uint8* raw,
                                   String& out) const noexcept override;

private:
    EnvQueryItemTypeDirection() noexcept;
};

} // namespace rocks
