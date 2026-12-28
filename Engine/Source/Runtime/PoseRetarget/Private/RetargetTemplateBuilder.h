#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetBuildCache.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

// 리타깃 에셋의 실행 사본을 만든다(Docs/Design/PoseRetarget 5.1·5.2절). 켤 프로필을 먼저 풀어,
// 부르는 쪽이 이미 만든 조합인지 볼 수 있게 한다. cache는 이 객체보다 오래 살아야 한다.
//
//   RetargetTemplateBuilder builder(assets, access, allocator, asset, cache);
//   if (auto activated = builder.Activate(options, active); !activated) { ... }
//   auto made = builder.Build(active.View(), options.warnsIssues);
class RetargetTemplateBuilder final : public RetargetStepCreateContext {
public:
    RetargetTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                            Allocator& allocator, ObjectHandle retarget,
                            RetargetBuildCache& cache) noexcept;

    // options가 켜는 프로필의 번호를 켜는 차례로 out에 담는다. 없는 이름은 경고하고 건너뛴다.
    // warnsIssues는 보지 않는다. 오류: 에셋을 읽지 못함, OutOfMemory.
    Result<void> Activate(const RetargetBuildOptions& options, Array<uint32>& out) noexcept;

    // active의 프로필을 켠 사본을 만든다. Activate 뒤에 한 번 부른다. 에셋의 잘못은 cache마다 한
    // 번만 알린다. 오류: BuildRetargetTemplate의 것.
    Result<SharedPtr<const RetargetTemplate>> Build(Span<const uint32> active,
                                                    bool warnsIssues) noexcept;

    Result<SharedPtr<const IkRigTemplate>> Rig(ObjectHandle rig) noexcept override;
    const RetargetPose* FindTargetPose(Name name) const noexcept override;

private:
    Result<void> ReadName(const PoseRetarget& retarget) noexcept;
    Result<void> ActivateNames(const PoseRetarget& retarget, Span<const Name> names,
                               RetargetProfileSet& out) noexcept;
    Result<void> WarnUnknownProfile(Name name) noexcept;
    Result<void> Fill(const PoseRetarget& retarget, Span<const uint32> active,
                      bool warnsIssues) noexcept;
    Result<void> WarnIssues(const PoseRetarget& retarget) noexcept;
    Result<void> FillRig(ObjectHandle rig, const Array<RetargetPose>& poses, Name poseName,
                         RetargetRig& out) noexcept;
    Result<void> AddSteps(Span<const ObjectHandle> definitions) noexcept;

    ObjectHandle handle_;
    RetargetBuildCache& cache_;
    // assetName_이 가리킨다.
    String name_;
    const PoseRetarget* retarget_ = nullptr;
    RetargetTemplate* output_ = nullptr;
};

} // namespace rocks
