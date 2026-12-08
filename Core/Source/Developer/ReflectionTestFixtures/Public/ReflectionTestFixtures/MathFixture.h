#pragma once

#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Platform/Memory.h>

// 수학 미러 필드·함수 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f4 — Sparks host의
// 수학 값 대응). 미러 14종 Notify 필드, setter 필드(aimed — Apply가 호출 수를 센다), 읽기 getter
// 필드 (viewed — getter는 메모리에 (1, 0, 0)을 더한 값), ReadOnly 미러 필드(fixed), float32 단일
// 값, 표 밖 미러(cell)·미러 Optional(maybe), 수학 매개변수·반환 함수를 둔다. 생성 setter를 모듈 밖
// 시험에서 거치므로 클래스를 export한다.
namespace rocks::reflection_fixture {

// float quiet NaN의 비트다(MathTarget::Broken).
ROCKS_CONSTANT inline constexpr uint32 QuietNaNBits = 0x7FC00000u;

ROCKS_CLASS(ScriptType)
class ROCKS_REFLECTIONTESTFIXTURES_API MathTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec2 flat;
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec2d flatPrecise;
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec3 offset;
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec3d offsetPrecise;
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec4 weights;
    ROCKS_PROPERTY(Notify, ScriptWritable) Vec4d weightsPrecise;
    ROCKS_PROPERTY(Notify, ScriptWritable) Quat turn;
    ROCKS_PROPERTY(Notify, ScriptWritable) Quatd turnPrecise;
    ROCKS_PROPERTY(Notify, ScriptWritable) Rotator<float> heading;
    ROCKS_PROPERTY(Notify, ScriptWritable) Rotator<double> headingPrecise;
    ROCKS_PROPERTY(Notify, ScriptWritable) LinearColor tint;
    ROCKS_PROPERTY(Notify, ScriptWritable) Transform placement;
    ROCKS_PROPERTY(Notify, ScriptWritable) Transform3f pose;
    ROCKS_PROPERTY(Notify, ScriptWritable) Transform3d posePrecise;
    ROCKS_PROPERTY(Notify, Apply = "OnAimed", ScriptWritable) Vec3 aimed;
    ROCKS_PROPERTY(Notify, Getter = "ViewedOffset", ScriptWritable) Vec3 viewed;
    ROCKS_PROPERTY(ReadOnly, ScriptReadOnly) Vec3 fixed;
    ROCKS_PROPERTY(Notify, ScriptWritable) float ratio = 0.0f;
    ROCKS_PROPERTY() IntVec3 cell;
    ROCKS_PROPERTY(ScriptWritable) Optional<Vec3> maybe;

    ROCKS_SETTER(SetAimed, aimed)

    // aimed setter가 값을 바꾼 뒤 부른다(호출 수 — setter가 한 번 불렸는지).
    void OnAimed() noexcept {
        ++aimedApplies;
    }

    // viewed의 읽기 getter다(메모리 + (1, 0, 0)).
    Vec3 ViewedOffset() const noexcept {
        return Vec3(viewed.x + 1.0f, viewed.y, viewed.z);
    }

    // value에 (1, 2, 3)을 더한 double 벡터다. 부를 때마다 calls가 1 오른다(파괴 지연 건너뜀 시험).
    ROCKS_FUNCTION(ScriptCallable) Vec3d Shift(const Vec3& value) noexcept {
        ++calls;
        return Vec3d(value.x + 1.0, value.y + 2.0, value.z + 3.0);
    }

    // rotation과 이동 (1, 2, 3)·크기 2의 TRS다. fail이면 NotFound다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<Transform> Compose(const Quat& rotation, bool fail) noexcept {
        ++calls;
        if (fail) {
            return Result<Transform>::Failure(ErrorCode::NotFound);
        }

        Transform value;
        value.rotation = Quatd(rotation.x, rotation.y, rotation.z, rotation.w);
        value.translation = Vec3d(1.0, 2.0, 3.0);
        value.scale = Vec3d(2.0, 2.0, 2.0);
        return Result<Transform>::Success(value);
    }

    // value의 각 성분을 float로 줄인 회전이다.
    ROCKS_FUNCTION(ScriptCallable)
    Rotator<float> Narrow(const Rotator<double>& value) const noexcept {
        return Rotator<float>(static_cast<float>(value.pitch), static_cast<float>(value.yaw),
                              static_cast<float>(value.roll));
    }

    // NaN 성분이 든 벡터다(엔진 → VM 유한성 거부 시험).
    ROCKS_FUNCTION(ScriptCallable) Vec3 Broken() const noexcept {
        return Vec3(platform::BitCast<float>(QuietNaNBits), 0.0f, 0.0f);
    }

    ROCKS_NATIVE() int32 calls = 0;
    ROCKS_NATIVE() int32 aimedApplies = 0;
};

} // namespace rocks::reflection_fixture
