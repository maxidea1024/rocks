#include "SkeletalMeshAttributeModes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 애니메이션 속성을 섞는 방식을 설정에서 읽는다(Docs/Design/AnimationRuntime 10.3절).
namespace rocks {

namespace skeletal_mesh_attribute_modes {

constexpr LogCategory LogSkeletalMeshAttributeModes{"WorldIntegration.SkeletalMeshAttributeModes"};

} // namespace skeletal_mesh_attribute_modes

SkeletalMeshAttributeModes::SkeletalMeshAttributeModes(Allocator& allocator) noexcept
    : table_(allocator), applied_(allocator) {
}

bool SkeletalMeshAttributeModes::IsPlain(const AnimationAttributeSettings& settings) noexcept {
    return settings.defaultBlendMode == AnimationAttributeBlendMode::Blend &&
           settings.blendModes.IsEmpty();
}

bool SkeletalMeshAttributeModes::IsCurrent(const AnimationAttributeSettings& settings,
                                           const NamePool& names) const noexcept {
    if ((!settings.blendModes.IsEmpty() && names_ != &names) ||
        applied_.defaultBlendMode != settings.defaultBlendMode ||
        applied_.blendModes.Size() != settings.blendModes.Size()) {
        return false;
    }

    for (usize index = 0; index < settings.blendModes.Size(); ++index) {
        const AnimationAttributeBlendModeSetup& mine = applied_.blendModes[index];
        const AnimationAttributeBlendModeSetup& other = settings.blendModes[index];
        if (mine.mode != other.mode || mine.name.View() != other.name.View()) {
            return false;
        }
    }

    return true;
}

Result<void> SkeletalMeshAttributeModes::Update(const AnimationAttributeSettings& settings,
                                                NamePool& names) noexcept {
    // 처음의 표는 처음의 설정과 같다.
    if (IsCurrent(settings, names)) {
        return Result<void>::Success();
    }

    Allocator& allocator = applied_.blendModes.GetAllocator();
    AnimationAttributeBlendModeTable table(allocator);
    AnimationAttributeSettings applied(allocator);
    table.SetDefault(settings.defaultBlendMode);
    applied.defaultBlendMode = settings.defaultBlendMode;
    for (const AnimationAttributeBlendModeSetup& setup : settings.blendModes) {
        auto name = names.TryIntern(setup.name.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = table.TrySet(name.Value(), setup.mode); !set) {
            return set;
        }

        AnimationAttributeBlendModeSetup copy(allocator);
        copy.mode = setup.mode;
        if (auto copied = copy.name.TryAssign(setup.name.View()); !copied) {
            return copied;
        }

        if (auto added = applied.blendModes.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    table_ = Move(table);
    applied_ = Move(applied);
    names_ = &names;
    warned_ = false;
    return Result<void>::Success();
}

// --- 컴포넌트 ---

const AnimationAttributeBlendModeTable* SkeletalMeshComponent::AttributeModes() noexcept {
    using skeletal_mesh_attribute_modes::LogSkeletalMeshAttributeModes;
    // 설정의 자리는 문맥이 있는 동안 바뀌지 않으므로 한 번만 찾는다.
    if (attributeSettings_ == nullptr) {
        attributeSettings_ = AnimationAttributeSettings::Find(GetWorld());
    }

    const AnimationAttributeSettings* const settings = attributeSettings_;
    if (settings == nullptr || SkeletalMeshAttributeModes::IsPlain(*settings)) {
        return nullptr;
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    if (!attributeModes_) {
        auto made = UniquePtr<SkeletalMeshAttributeModes>::TryMake(allocator, allocator);
        if (!made) {
            Log::Warning(LogSkeletalMeshAttributeModes,
                         "Blend modes of animation attributes were not read for skinned mesh "
                         "{Mesh}: {Error}",
                         GetSkinnedAsset().asset, ErrorCodeName(made.Error()));
            return nullptr;
        }

        attributeModes_ = Move(made.Value());
    }

    NamePool* const names = AnimationNames();
    auto updated = names != nullptr ? attributeModes_->Update(*settings, *names)
                                    : Result<void>::Failure(ErrorCode::NotReady);
    if (!updated && attributeModes_->TakeWarning()) {
        // 앞의 방식을 그대로 쓴다.
        Log::Warning(LogSkeletalMeshAttributeModes,
                     "Changed blend modes of animation attributes were not read for skinned mesh "
                     "{Mesh}: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(updated.Error()));
    }

    return &attributeModes_->Table();
}

} // namespace rocks
