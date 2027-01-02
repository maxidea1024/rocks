#pragma once

#include <Base/Types.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 게임 쪽 채널 쓰기·읽기 값의 종류다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.7절 — UE UNiagaraDataChannelWriter의 WriteFloat·WriteVector…
// 목록). C++ 값 타입은 Float double, Vec2 Vec2d, Vec3·Position Vec3d, Vec4 Vec4d, Quat Quatd, Color
// LinearColor, Int int32, Bool bool, Id PlumeParticleId다.
enum class PlumeChannelValueKind : uint8 {
    Float,
    Vec2,
    Vec3,
    Vec4,
    Quat,
    Color,
    Int,
    Bool,
    Id,
    Position,
};

// 채널 변수 타입 variable에 kind 값을 쓰고 읽을 수 있는가. float·double 변수는 Float, 사용자 enum
// 변수는 Int다(UE WriteEnum은 int로 쓴다). randInfo·struct는 b1에서 게임 쪽 값이 없다.
ROCKS_PLUME_API bool PlumeChannelAccepts(PlumeTypeId variable, PlumeChannelValueKind kind) noexcept;

// kind 값 이름이다(Warning 문구용 — "float", "vec3" …).
ROCKS_PLUME_API const char* PlumeChannelValueKindName(PlumeChannelValueKind kind) noexcept;

} // namespace rocks
