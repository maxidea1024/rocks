#include <Core/Math/MathUtility.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/ComponentValueChecks.h>

#include "PostProcessFields.h"

// 후처리 설정 범위 검사다(Docs/Design/EngineRuntime 27.5절, D5).
namespace rocks {

namespace {

constexpr float MaxMatteBoxPitch = 90.0f;
constexpr float MaxMatteBoxRoll = 360.0f;

// 모든 필드가 표의 범위 안인지 본다. 표지가 꺼진 값도 본다.
struct PostProcessRangeVisitor {
    const PostProcessSettings& settings;
    bool valid = true;

    static bool Inside(float value, PostProcessRange range) noexcept {
        return component_checks::InRange(value, range.minimum, range.maximum);
    }

    static bool Inside(double value, PostProcessRange range) noexcept {
        return math::IsFinite(value) && value >= static_cast<double>(range.minimum) &&
               value <= static_cast<double>(range.maximum);
    }

    static bool Inside(const Vec2d& value, PostProcessRange range) noexcept {
        return Inside(value.x, range) && Inside(value.y, range);
    }

    static bool Inside(const Vec4d& value, PostProcessRange range) noexcept {
        return Inside(value.x, range) && Inside(value.y, range) && Inside(value.z, range) &&
               Inside(value.w, range);
    }

    static bool Inside(const LinearColor& value, PostProcessRange range) noexcept {
        return Inside(value.r, range) && Inside(value.g, range) && Inside(value.b, range) &&
               Inside(value.a, range);
    }

    static bool Inside(const PostProcessMatteBoxFlag& flag, PostProcessRange) noexcept {
        return component_checks::InRange(flag.pitch, -MaxMatteBoxPitch, MaxMatteBoxPitch) &&
               component_checks::InRange(flag.roll, 0.0f, MaxMatteBoxRoll) &&
               component_checks::NonNegative(flag.length);
    }

    template <class T>
    void Lerp(bool PostProcessSettings::*, T PostProcessSettings::* value,
              PostProcessRange range = {}) noexcept {
        valid = valid && Inside(settings.*value, range);
    }

    template <class T, usize Count>
    void Lerp(bool PostProcessSettings::*, T (PostProcessSettings::*values)[Count]) noexcept {
        for (const T& value : settings.*values) {
            valid = valid && Inside(value, PostProcessRange{});
        }
    }

    void FocalDistance(bool PostProcessSettings::*, float PostProcessSettings::* value,
                       PostProcessRange range) noexcept {
        valid = valid && Inside(settings.*value, range);
    }

    void Set(bool PostProcessSettings::*, bool PostProcessSettings::*) noexcept {
    }

    void SetNumber(bool PostProcessSettings::*, float PostProcessSettings::* value,
                   PostProcessRange range) noexcept {
        valid = valid && Inside(settings.*value, range);
    }

    void Integer(bool PostProcessSettings::*, int32 PostProcessSettings::* value, int32 minimum,
                 int32 maximum) noexcept {
        valid = valid && settings.*value >= minimum && settings.*value <= maximum;
    }

    template <class T>
    void Enum(bool PostProcessSettings::*, T PostProcessSettings::* value, T last) noexcept {
        valid = valid && static_cast<uint8>(settings.*value) <= static_cast<uint8>(last);
    }
};

// 표의 범위를 벗어난 유한한 숫자를 가까운 끝으로 옮긴다. 편집 경로가 비유한 값과 모르는 enum 값을
// 이미 거부하므로 그 둘은 그대로 둔다.
struct PostProcessClampVisitor {
    PostProcessSettings& settings;

    static void Move(float& value, PostProcessRange range) noexcept {
        value = math::Clamp(value, range.minimum, range.maximum);
    }

    static void Move(double& value, PostProcessRange range) noexcept {
        value = math::Clamp(value, static_cast<double>(range.minimum),
                            static_cast<double>(range.maximum));
    }

    static void Move(Vec2d& value, PostProcessRange range) noexcept {
        Move(value.x, range);
        Move(value.y, range);
    }

    static void Move(Vec4d& value, PostProcessRange range) noexcept {
        Move(value.x, range);
        Move(value.y, range);
        Move(value.z, range);
        Move(value.w, range);
    }

    static void Move(LinearColor& value, PostProcessRange range) noexcept {
        Move(value.r, range);
        Move(value.g, range);
        Move(value.b, range);
        Move(value.a, range);
    }

    static void Move(PostProcessMatteBoxFlag& flag, PostProcessRange) noexcept {
        flag.pitch = math::Clamp(flag.pitch, -MaxMatteBoxPitch, MaxMatteBoxPitch);
        flag.roll = math::Clamp(flag.roll, 0.0f, MaxMatteBoxRoll);
        flag.length = math::Max(flag.length, 0.0f);
    }

    template <class T>
    void Lerp(bool PostProcessSettings::*, T PostProcessSettings::* value,
              PostProcessRange range = {}) noexcept {
        Move(settings.*value, range);
    }

    template <class T, usize Count>
    void Lerp(bool PostProcessSettings::*, T (PostProcessSettings::*values)[Count]) noexcept {
        for (T& value : settings.*values) {
            Move(value, PostProcessRange{});
        }
    }

    void FocalDistance(bool PostProcessSettings::*, float PostProcessSettings::* value,
                       PostProcessRange range) noexcept {
        Move(settings.*value, range);
    }

    void Set(bool PostProcessSettings::*, bool PostProcessSettings::*) noexcept {
    }

    void SetNumber(bool PostProcessSettings::*, float PostProcessSettings::* value,
                   PostProcessRange range) noexcept {
        Move(settings.*value, range);
    }

    void Integer(bool PostProcessSettings::*, int32 PostProcessSettings::* value, int32 minimum,
                 int32 maximum) noexcept {
        settings.*value = math::Clamp(settings.*value, minimum, maximum);
    }

    template <class T>
    void Enum(bool PostProcessSettings::*, T PostProcessSettings::*, T) noexcept {
    }
};

} // namespace

bool IsValidPostProcessSettings(const PostProcessSettings& settings) noexcept {
    PostProcessRangeVisitor visitor{settings};
    VisitPostProcessFields(visitor);
    return visitor.valid;
}

void ClampPostProcessSettings(PostProcessSettings& settings) noexcept {
    PostProcessClampVisitor visitor{settings};
    VisitPostProcessFields(visitor);
}

} // namespace rocks
