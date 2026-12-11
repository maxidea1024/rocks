#include "WorldInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ValueSame.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Component 앵커 굽기와 그 되쓰기다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.3절 — prefab
// Unpack은 앵커를 relative에 굽고, 그 undo는 옛 relative·앵커·frame을 되쓴다). 둘 다 relative
// 쓰기와 앵커 표 변경을 한 번에 하고 Transform 효과를 한 번만 낸다.
namespace rocks {

namespace {

constexpr LogCategory LogComponentAnchorBake{"World"};

// 쓰기가 끝났는데 변경 통지만 실패했다 — 굽기·되쓰기는 끝났으므로 성공으로 보고 원인을 남긴다
// (오류로 돌려주면 부른 쪽이 끝난 변경을 실패로 세어 되돌릴 수 없는 상태를 남긴다).
void WarnAnchorNotifyFailed(const char* operation, ObjectHandle component,
                            ErrorCode error) noexcept {
    Log::Warning(LogComponentAnchorBake,
                 "Component {Slot} anchor {Operation} was written but its change notification "
                 "failed: {Error}",
                 component.slot, operation, error);
}

bool IsIdentityTransform(const Transform& value) noexcept {
    const Transform identity = Transform::Identity();
    return value.rotation == identity.rotation && value.translation == identity.translation &&
           value.scale == identity.scale;
}

} // namespace

Result<Transform> World::ComputeComponentAnchorBake(ObjectHandle component) noexcept {
    if (auto target = CheckComponentAnchorTarget(component); !target) {
        return Result<Transform>::Failure(target.Error());
    }

    const Transform* anchor = FindComponentAnchor(component);
    if (anchor == nullptr) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    const ComponentAnchorFrame* frame = FindComponentAnchorFrame(component);
    return With<SceneComponent>(
        component, [&](SceneComponent& scene) noexcept -> Result<Transform> {
            const Transform& relative = scene.relative_;
            // 항등 앵커·frame은 곱하지 않는다 — relative bit가 그대로라 저장 byte가 바뀌지 않는다.
            if (IsIdentityTransform(*anchor) && (frame == nullptr || frame->identity)) {
                return Result<Transform>::Success(relative);
            }

            auto baked = BakeAnchoredRelative(relative, frame, *anchor);
            if (!baked) {
                return baked;
            }

            // 절대 성분은 월드 행렬에서 앵커·부모를 보지 않고 relative 성분이다(SceneComponent
            // WorldMatrix) — 옛 relative 성분을 그대로 두어야 월드가 같다(AttachTo KeepWorld와 같은
            // 규칙).
            Transform value = baked.Value();
            if (scene.absoluteLocation_) {
                value.translation = relative.translation;
            }

            if (scene.absoluteRotation_) {
                value.rotation = relative.rotation;
            }

            if (scene.absoluteScale_) {
                value.scale = relative.scale;
            }

            return Result<Transform>::Success(value);
        });
}

Result<Transform> World::BakeComponentAnchor(ObjectHandle component,
                                             const Transform* relative) noexcept {
    Transform baked;
    if (relative != nullptr) {
        if (!relative->IsValid()) {
            return Result<Transform>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto target = CheckComponentAnchorTarget(component); !target) {
            return Result<Transform>::Failure(target.Error());
        }

        if (FindComponentAnchor(component) == nullptr) {
            return Result<Transform>::Failure(ErrorCode::NotFound);
        }

        baked = *relative;
    } else {
        auto computed = ComputeComponentAnchorBake(component);
        if (!computed) {
            return computed;
        }

        baked = computed.Value();
    }

    auto written =
        With<SceneComponent>(component, [&](SceneComponent& scene) noexcept -> Result<void> {
            // 표지를 먼저 내린다 — relative 쓰기의 변경 통지 안 관찰자가 최종 월드 행렬(앵커 없음
            // × 구운 relative)을 본다. 표는 쓰기 뒤에 지운다(실패하면 표지만 되돌린다 — 다시 넣는
            // 할당이 없다).
            scene.anchored_ = false;
            const bool held = scene.HoldEditEffect(EditEffect::Transform);
            auto assigned = scene.AssignRelativeTransform(baked);
            if (!assigned && !detail::ValueSame<Transform>::Same(scene.relative_, baked)) {
                scene.anchored_ = true;
                if (!held) {
                    scene.ReleaseEditEffect(EditEffect::Transform);
                }

                return assigned;
            }

            // 통지 안 관찰자가 앵커를 다시 걸었으면(계약 위반) 그 앵커를 지우지 않는다 — 표지와
            // 표가 어긋나지 않게 두고 크게 드러낸다.
            const bool reanchored = scene.anchored_;
            if (!reanchored) {
                EraseComponentAnchor(component.slot);
            }

            scene.ReleaseEditEffect(EditEffect::Transform);
            scene.ApplyEditEffects(EditEffectBit(EditEffect::Transform));
            if (reanchored) {
                Log::Error(LogComponentAnchorBake,
                           "Component {Slot} was anchored again by a change observer while its "
                           "anchor was baked; the new anchor is kept",
                           component.slot);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!assigned) {
                WarnAnchorNotifyFailed("bake", component, assigned.Error());
            }

            return Result<void>::Success();
        });
    if (!written) {
        return Result<Transform>::Failure(written.Error());
    }

    return Result<Transform>::Success(baked);
}

Result<void> World::RestoreComponentAnchor(ObjectHandle component, const Transform& relative,
                                           const Transform& anchor,
                                           const ComponentAnchorFrame& frame) noexcept {
    if (!relative.IsValid() || !anchor.IsValid() ||
        (!frame.identity && !frame.components.IsValid())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto target = CheckComponentAnchorTarget(component); !target) {
        return target;
    }

    if (FindComponentAnchor(component) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표를 먼저 넣는다(할당 — 실패하면 넣은 것을 지운다). 표지가 내려가 있어 월드 행렬은 아직
    // 그대로다(앵커는 anchored_일 때만 읽는다).
    if (auto inserted = componentAnchors_.InsertOrAssign(component.slot, anchor); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    if (!frame.identity) {
        if (auto inserted = componentAnchorFrames_.InsertOrAssign(component.slot, frame);
            !inserted) {
            (void)componentAnchors_.Erase(component.slot);
            return Result<void>::Failure(inserted.Error());
        }
    }

    bool ran = false;
    auto written =
        With<SceneComponent>(component, [&](SceneComponent& scene) noexcept -> Result<void> {
            ran = true;
            scene.anchored_ = true;
            const bool held = scene.HoldEditEffect(EditEffect::Transform);
            auto assigned = scene.AssignRelativeTransform(relative);
            if (!assigned && !detail::ValueSame<Transform>::Same(scene.relative_, relative)) {
                scene.anchored_ = false;
                EraseComponentAnchor(component.slot);
                if (!held) {
                    scene.ReleaseEditEffect(EditEffect::Transform);
                }

                return assigned;
            }

            scene.ReleaseEditEffect(EditEffect::Transform);
            scene.ApplyEditEffects(EditEffectBit(EditEffect::Transform));
            if (!assigned) {
                WarnAnchorNotifyFailed("restore", component, assigned.Error());
            }

            return Result<void>::Success();
        });
    if (!written && !ran) {
        // 빌리기 실패다(검사가 SceneComponent임을 확인했으니 계약 위반) — 넣은 표만 치운다.
        EraseComponentAnchor(component.slot);
    }

    return written;
}

} // namespace rocks
