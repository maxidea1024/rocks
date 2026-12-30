#include <Core/Math/MathUtility.h>
#include <World/PostProcess/PostProcessBlending.h>

#include "PostProcessFields.h"

// 후처리 설정 덮어쓰기다(Docs/Design/EngineRuntime 27.5절, D5).
namespace rocks {

namespace {

float MixPostProcess(float from, float to, float weight) noexcept {
    // 가중치 1이면 반올림 없이 to다.
    return weight >= 1.0f ? to : from + weight * (to - from);
}

double MixPostProcess(double from, double to, float weight) noexcept {
    return weight >= 1.0f ? to : from + static_cast<double>(weight) * (to - from);
}

Vec2d MixPostProcess(const Vec2d& from, const Vec2d& to, float weight) noexcept {
    return Vec2d(MixPostProcess(from.x, to.x, weight), MixPostProcess(from.y, to.y, weight));
}

Vec4d MixPostProcess(const Vec4d& from, const Vec4d& to, float weight) noexcept {
    return Vec4d(MixPostProcess(from.x, to.x, weight), MixPostProcess(from.y, to.y, weight),
                 MixPostProcess(from.z, to.z, weight), MixPostProcess(from.w, to.w, weight));
}

LinearColor MixPostProcess(const LinearColor& from, const LinearColor& to, float weight) noexcept {
    return LinearColor(MixPostProcess(from.r, to.r, weight), MixPostProcess(from.g, to.g, weight),
                       MixPostProcess(from.b, to.b, weight), MixPostProcess(from.a, to.a, weight));
}

PostProcessMatteBoxFlag MixPostProcess(const PostProcessMatteBoxFlag& from,
                                       const PostProcessMatteBoxFlag& to, float weight) noexcept {
    PostProcessMatteBoxFlag flag;
    flag.pitch = MixPostProcess(from.pitch, to.pitch, weight);
    flag.roll = MixPostProcess(from.roll, to.roll, weight);
    flag.length = MixPostProcess(from.length, to.length, weight);
    return flag;
}

// 켜진 필드를 destination에 섞는다.
struct PostProcessOverrideVisitor {
    PostProcessSettings& destination;
    const PostProcessSettings& source;
    float weight;

    template <class T, class... Range>
    void Lerp(bool PostProcessSettings::* overridden, T PostProcessSettings::* value,
              Range...) noexcept {
        if (source.*overridden) {
            destination.*value = MixPostProcess(destination.*value, source.*value, weight);
        }
    }

    template <class T, usize Count>
    void Lerp(bool PostProcessSettings::* overridden,
              T (PostProcessSettings::*values)[Count]) noexcept {
        if (source.*overridden) {
            for (usize index = 0; index < Count; ++index) {
                (destination.*values)[index] =
                    MixPostProcess((destination.*values)[index], (source.*values)[index], weight);
            }
        }
    }

    void FocalDistance(bool PostProcessSettings::* overridden, float PostProcessSettings::* value,
                       PostProcessRange range) noexcept {
        // 초점 거리 0은 "DOF 끔" 표지라 어느 쪽이든 0이면 보간하지 않고 그대로 쓴다(UE
        // SceneView.cpp:1780).
        if (destination.*value == 0.0f || source.*value == 0.0f) {
            Set(overridden, value);
        } else {
            Lerp(overridden, value, range);
        }
    }

    template <class T, class... Limits>
    void Set(bool PostProcessSettings::* overridden, T PostProcessSettings::* value,
             Limits...) noexcept {
        if (source.*overridden) {
            destination.*value = source.*value;
        }
    }

    void SetNumber(bool PostProcessSettings::* overridden, float PostProcessSettings::* value,
                   PostProcessRange) noexcept {
        Set(overridden, value);
    }

    void Integer(bool PostProcessSettings::* overridden, int32 PostProcessSettings::* value, int32,
                 int32) noexcept {
        Set(overridden, value);
    }

    template <class T>
    void Enum(bool PostProcessSettings::* overridden, T PostProcessSettings::* value, T) noexcept {
        Set(overridden, value);
    }
};

// 표지를 합친다.
struct PostProcessMergeVisitor {
    PostProcessSettings& destination;
    const PostProcessSettings& source;

    void Merge(bool PostProcessSettings::* overridden) noexcept {
        destination.*overridden = destination.*overridden || source.*overridden;
    }

    void Lerp(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }

    void FocalDistance(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }

    void Set(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }

    void SetNumber(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }

    void Integer(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }

    void Enum(bool PostProcessSettings::* overridden, auto...) noexcept {
        Merge(overridden);
    }
};

} // namespace

void OverridePostProcessSettings(PostProcessSettings& destination,
                                 const PostProcessSettings& source, float weight) noexcept {
    // UE OverridePostProcessSettings(SceneView.cpp:1622): weight > 1은 1로 자르고(+inf 포함 —
    // :1638), 0 이하는 아무것도 하지 않는다. NaN은 값을 망가뜨리므로 무시한다(UE에 없는 방어).
    if (math::IsNaN(weight) || !(weight > 0.0f)) {
        return;
    }

    PostProcessOverrideVisitor visitor{destination, source, weight > 1.0f ? 1.0f : weight};
    VisitPostProcessFields(visitor);
}

void MergePostProcessOverrides(PostProcessSettings& destination,
                               const PostProcessSettings& source) noexcept {
    PostProcessMergeVisitor visitor{destination, source};
    VisitPostProcessFields(visitor);
}

} // namespace rocks
