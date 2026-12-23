#include <Core/Math/MathUtility.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/ComponentValueChecks.h>

#include "PostProcessFields.h"

// 후처리 설정 범위 검사다(Docs/Design/EngineRuntime 27.5절, D5).
namespace rocks {

namespace {

// 모든 필드가 표의 범위 안인지 본다. 표지가 꺼진 값도 본다.
struct PostProcessRangeVisitor {
    static constexpr float MaxMatteBoxPitch = 90.0f;
    static constexpr float MaxMatteBoxRoll = 360.0f;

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

} // namespace

bool IsValidPostProcessSettings(const PostProcessSettings& settings) noexcept {
    PostProcessRangeVisitor visitor{settings};
    VisitPostProcessFields(visitor);
    return visitor.valid;
}

} // namespace rocks
