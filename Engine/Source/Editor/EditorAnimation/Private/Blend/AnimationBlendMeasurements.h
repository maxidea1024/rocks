#pragma once

#include <Animation/ClipSource.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class Skeleton;
struct AnimationBlendAnalysis;

} // namespace rocks

namespace rocks::editor {

// 열린 블렌드의 분석 설정으로 클립을 재고 기억한다(Docs/Design/AnimationBlend 10.4, 10.5.5절). 끄는
// 동안 프레임마다 물어도 클립, 스켈레톤, 블렌드가 바뀐 때만 다시 잰다. 재지 못한 까닭도 기억한다.
//
// 사용 예:
//   AnimationBlendMeasurements measurements(allocator);
//   measurements.Start(packages, blend);
//   if (measurements.UsesAnalysis(0)) {
//       auto speed = measurements.Measure(clip, 0, sample.rateScale);
//   }
//
// 클립마다 재생 자료를 갖고 있으므로 창이 닫힐 때 Release를 부른다. 소유 스레드 전용이다.
class AnimationBlendMeasurements final {
public:
    explicit AnimationBlendMeasurements(Allocator& allocator) noexcept;
    ~AnimationBlendMeasurements() noexcept;

    AnimationBlendMeasurements(const AnimationBlendMeasurements&) = delete;
    AnimationBlendMeasurements& operator=(const AnimationBlendMeasurements&) = delete;

    // blend는 packages의 열린 AnimationBlend다. packages는 Release까지 산다. 앞에 기억한 것은
    // 버린다.
    void Start(EditorPackageSet& packages, ObjectHandle blend) noexcept;
    void Release() noexcept;

    // 클립에서 재는 축인지다. 한 장 표본이 하나라도 있으면 모두 거짓이다(UE와 같다).
    bool UsesAnalysis(uint32 axis) const noexcept;

    // clip을 axis의 설정으로 잰 값이다. rateScale은 표본의 배율이다. clip은 블렌드와 스켈레톤이
    // 같은 열린 클립이다.
    //
    // 오류: Release 뒤이거나 분석이 없는 축 NotReady, 클립의 원본이나 스켈레톤을 쓸 수 없음
    // CorruptData, 나머지는 AnalyzeAnimationClip과 같다. 잠깐의 오류(Busy, OutOfMemory)는 기억하지
    // 않는다.
    Result<float> Measure(ObjectHandle clip, uint32 axis, float rateScale) noexcept;

private:
    // 잰 값 하나다.
    struct Value {
        uint32 axis = 0;
        float rateScale = 1.0f;
        float value = 0.0f;
        ErrorCode error = ErrorCode::None;
    };

    struct Clip {
        explicit Clip(Allocator& allocator) noexcept : playback(allocator), values(allocator) {
        }

        ObjectHandle object{};
        uint64 stamp = 0;
        // 재생 자료를 만들지 못한 까닭이다.
        ErrorCode error = ErrorCode::None;
        ClipPlayback playback;
        Array<Value> values;
    };

    // 바뀐 블렌드와 스켈레톤에서 잰 것을 버린다. 스켈레톤을 쓸 수 없으면 그 까닭이다.
    Result<ObjectHandle> Refresh() noexcept;
    // clip의 재생 자료다. 바뀌었으면 다시 만든다.
    Result<Clip*> FindClip(ObjectHandle clip, ObjectHandle skeleton) noexcept;
    Result<void> BuildPlayback(ObjectHandle clip, ObjectHandle skeleton,
                               ClipPlayback& out) const noexcept;
    Result<float> Analyze(const Clip& clip, ObjectHandle skeleton, uint32 axis,
                          float rateScale) const noexcept;

    Allocator& allocator_;
    EditorPackageSet* packages_ = nullptr;
    ObjectHandle blend_{};
    uint64 blendStamp_ = 0;
    ObjectHandle skeleton_{};
    uint64 skeletonStamp_ = 0;
    ErrorCode skeletonError_ = ErrorCode::None;
    Array<UniquePtr<Clip>> clips_;
};

} // namespace rocks::editor
