#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/Environment/ReflectionCaptureComponent.h>

namespace rocks {

// 구 영향 반사 캡처다(UE USphereReflectionCaptureComponent — Docs/Design/EngineRuntime 27.6절).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Sphere Reflection Capture", HiddenInPicker)
class ROCKS_WORLD_API SphereReflectionCaptureComponent : public ReflectionCaptureComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 영향 반지름(cm, UE ReflectionCaptureComponent.cpp:1321)이다.
    static constexpr float DefaultInfluenceRadius = 3000.0f;

    explicit SphereReflectionCaptureComponent(Allocator& allocator) noexcept
        : ReflectionCaptureComponent(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;

    // 영향 구와 가운데의 작은 구다(UE DrawRadius0, DrawRadius1).
    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

    float InfluenceRadius() const noexcept {
        return influenceRadius_;
    }

    // 오류: 비유한(UE에 UIMin뿐이다).
    Result<void> SetInfluenceRadius(float radius) noexcept;

    double InfluenceBoundingRadius() const noexcept override {
        return static_cast<double>(influenceRadius_);
    }

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "influenceRadius",
                   Edit, Category = "Reflection Capture", SliderMin = 8, SliderMax = 16384,
                   Units = "Centimeters", Help = "Radius of the area the capture affects.")
    float influenceRadius_ = DefaultInfluenceRadius;
    ROCKS_SETTER(AssignInfluenceRadius, influenceRadius_)
};

} // namespace rocks
