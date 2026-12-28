// Actor의 범위를 다른 Actor의 변환으로 옮기기(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsCopy.h"
#include "ComponentMeasure.h"
#include "RelativeTransformEdit.h"
#include "VirtualTextureEditorAllocator.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <World/Actor.generated.h>
#include <World/Editor/BoundsCopyComponent.generated.h>
#include <World/Editor/BoundsCopyComponent.h>
#include <World/EntityRef.h>
#include <World/LevelStrip.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

using CopyResult = Result<BoundsCopyResult>;

// 두께가 없는 축의 반 크기(cm)다. 0으로 두면 옮긴 Actor가 사라진다.
constexpr double BoundsCopyFlatExtent = 0.5;

// component의 값과, 그것이 가리키는 두 Actor의 root다.
struct BoundsCopyRequest {
    BoundsCopyProblem problem = BoundsCopyProblem::None;
    ObjectHandle ownActor;
    ObjectHandle ownRoot;
    ObjectHandle sourceActor;
    ObjectHandle sourceRoot;
    bool sourceCollidingOnly = false;
    bool keepsOwnBounds = false;
    bool ownCollidingOnly = false;
    bool copies[3] = {true, true, true};
};

CopyResult CopyProblem(BoundsCopyProblem problem) noexcept {
    BoundsCopyResult result;
    result.problem = problem;
    return CopyResult::Success(result);
}

Result<ObjectHandle> RootOf(World& world, ObjectHandle actor) noexcept {
    return world.With<Actor>(actor, [](Actor& value) noexcept {
        return Result<ObjectHandle>::Success(value.RootComponent());
    });
}

Result<BoundsCopyRequest> ReadCopyRequest(World& world, ObjectHandle component) noexcept {
    using RequestResult = Result<BoundsCopyRequest>;
    BoundsCopyRequest request;
    EntityRef source(VirtualTextureEditorAllocator());
    auto read = world.With<BoundsCopyComponent>(
        component, [&](BoundsCopyComponent& value) noexcept -> Result<void> {
            auto made = value.boundsSourceActor.ToRef(VirtualTextureEditorAllocator());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            source = Move(made.Value());
            request.problem = value.boundsSourceActor.IsNull() ? BoundsCopyProblem::NoSource
                                                               : BoundsCopyProblem::None;
            request.sourceCollidingOnly = value.useCollidingComponentsForSourceBounds;
            request.keepsOwnBounds = value.keepOwnBoundsScale;
            request.ownCollidingOnly = value.useCollidingComponentsForOwnBounds;
            request.copies[0] = value.copyXBounds;
            request.copies[1] = value.copyYBounds;
            request.copies[2] = value.copyZBounds;
            return Result<void>::Success();
        });
    if (!read) {
        return RequestResult::Failure(read.Error());
    }

    if (request.problem != BoundsCopyProblem::None) {
        return RequestResult::Success(request);
    }

    request.ownActor = world.GetOwningActor(component);
    auto level = world.GetActorLevel(request.ownActor);
    if (!level) {
        return RequestResult::Failure(level.Error());
    }

    request.sourceActor = world.GetOwningActor(world.Resolve(source, level.Value()));
    if (request.sourceActor.IsNull()) {
        request.problem = BoundsCopyProblem::SourceMissing;
        return RequestResult::Success(request);
    }

    auto ownRoot = RootOf(world, request.ownActor);
    auto sourceRoot = RootOf(world, request.sourceActor);
    if (!ownRoot || !sourceRoot) {
        return RequestResult::Failure(!ownRoot ? ownRoot.Error() : sourceRoot.Error());
    }

    request.ownRoot = ownRoot.Value();
    request.sourceRoot = sourceRoot.Value();
    request.problem = request.ownRoot.IsNull() || request.sourceRoot.IsNull()
                          ? BoundsCopyProblem::NoRoot
                          : BoundsCopyProblem::None;
    return RequestResult::Success(request);
}

// actor의 component 가운데 type이고 등록된 것이다. 쿠킹에서 빠지는 것(아이콘 등)은 뺀다.
Result<void> CollectMeasured(World& world, ObjectHandle actor, TypeId type, bool collidingOnly,
                             Array<ObjectHandle>& out) noexcept {
    ObjectAccessScope scope(world.Access());
    Array<ObjectHandle> components(VirtualTextureEditorAllocator());
    auto listed = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return components.TryAppend(owner.Components()); });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            continue;
        }

        auto isKind = IsWorldObjectOf(world, component, type);
        auto isEditorOnly = IsUnderEditorOnlyClass(world.Objects(), world.Access(), component);
        if (!isKind || !isEditorOnly) {
            return Result<void>::Failure(!isKind ? isKind.Error() : isEditorOnly.Error());
        }

        if (!isKind.Value() || isEditorOnly.Value()) {
            continue;
        }

        auto isTaken = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return Result<bool>::Success(scene.IsRegistered() &&
                                         (!collidingOnly || scene.IsCollisionEnabled()));
        });
        if (!isTaken) {
            return Result<void>::Failure(isTaken.Error());
        }

        if (isTaken.Value()) {
            if (auto pushed = out.TryPushBack(component); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 원점과 크기가 월드 그대로이고 회전만 rotation인 좌표계로 옮기는 행렬이다.
Mat4d ToRotatedFrame(const Quatd& rotation) noexcept {
    return Transform(rotation.Conjugate(), Vec3d::Zero(), Vec3d::One()).ToMatrix();
}

// 크기를 뺀 공간의 값(cm)을 배율로 나눈다. 배율이 0이면 0이다.
double Unscaled(double value, double scale) noexcept {
    return scale != 0.0 ? value / scale : 0.0;
}

// 평평한 축의 반 크기는 0이다. 배율로 나누기 전에 길이로 가린다.
double UnscaledExtent(double extent, double scale) noexcept {
    return extent * 2.0 > FlatBoundsSize ? Unscaled(extent, math::Abs(scale)) : 0.0;
}

double ThickenedExtent(double half) noexcept {
    return half * 2.0 > FlatBoundsSize ? half : BoundsCopyFlatExtent;
}

// 자기 크기가 없는 축은 배율을 지킨다.
double CopiedScale(bool copies, double current, double sourceExtent, double ownExtent) noexcept {
    return copies && ownExtent > 0.0 ? sourceExtent / ownExtent : current;
}

} // namespace

CopyResult BoundsCopy::CopyRotation(World& world, ObjectHandle component) noexcept {
    auto read = ReadCopyRequest(world, component);
    if (!read) {
        return CopyResult::Failure(read.Error());
    }

    const BoundsCopyRequest& request = read.Value();
    if (request.problem != BoundsCopyProblem::None) {
        return CopyProblem(request.problem);
    }

    auto rotation = world.With<SceneComponent>(request.sourceRoot, [](SceneComponent& at) noexcept {
        return Result<Quatd>::Success(at.WorldQuaternion());
    });
    if (!rotation) {
        return CopyResult::Failure(rotation.Error());
    }

    auto relative = world.With<SceneComponent>(request.ownRoot, [&](SceneComponent& own) noexcept {
        return own.TryRelativeTransformForWorld(own.WorldLocation(), rotation.Value());
    });
    if (!relative) {
        return CopyProblem(BoundsCopyProblem::ParentPlacement);
    }

    auto written = EditRelativeTransform(world, request.ownRoot, relative.Value());
    return written ? CopyProblem(BoundsCopyProblem::None) : CopyResult::Failure(written.Error());
}

CopyResult BoundsCopy::CopyBounds(World& world, EditorPackageSet& packages,
                                  ObjectHandle component) noexcept {
    auto read = ReadCopyRequest(world, component);
    if (!read) {
        return CopyResult::Failure(read.Error());
    }

    const BoundsCopyRequest& request = read.Value();
    if (request.problem != BoundsCopyProblem::None) {
        return CopyProblem(request.problem);
    }

    Quatd rotation;
    Vec3d scale;
    Mat4d toOwn;
    auto placed = world.With<SceneComponent>(
        request.ownRoot, [&](SceneComponent& root) noexcept -> Result<void> {
            rotation = root.WorldQuaternion();
            scale = root.WorldScale3D();
            // 자기 범위는 크기를 뺀 로컬 공간에서 잰다. 그래서 크기가 0인 축도 되돌릴 수 있다.
            toOwn = Transform(rotation, root.WorldLocation(), Vec3d::One())
                        .ToMatrix()
                        .TryInverse()
                        .Value();
            return Result<void>::Success();
        });
    if (!placed) {
        return CopyResult::Failure(placed.Error());
    }

    Array<ObjectHandle> sources(VirtualTextureEditorAllocator());
    Array<ObjectHandle> owns(VirtualTextureEditorAllocator());
    auto collected =
        CollectMeasured(world, request.sourceActor, ObjectTypeIdOf<PrimitiveComponent>(),
                        request.sourceCollidingOnly, sources);
    if (collected && request.keepsOwnBounds) {
        collected = CollectMeasured(world, request.ownActor, ObjectTypeIdOf<SceneComponent>(),
                                    request.ownCollidingOnly, owns);
    }

    if (!collected) {
        return CopyResult::Failure(collected.Error());
    }

    // 처음에는 아직 읽지 않은 메시를 모으고, 크기를 읽은 뒤 다시 센다.
    const Mat4d toFrame = ToRotatedFrame(rotation);
    AssetBoundsReader reader(VirtualTextureEditorAllocator());
    auto source = MeasureComponents(world, sources.View(), toFrame, reader);
    auto own = MeasureComponents(world, owns.View(), toOwn, reader);
    if (!source || !own) {
        return CopyResult::Failure(!source ? source.Error() : own.Error());
    }

    if (auto opened = reader.Read(packages, packages.Hooks()); !opened) {
        return CopyResult::Failure(opened.Error());
    }

    source = MeasureComponents(world, sources.View(), toFrame, reader);
    own = MeasureComponents(world, owns.View(), toOwn, reader);
    if (!source || !own) {
        return CopyResult::Failure(!source ? source.Error() : own.Error());
    }

    BoundsCopyResult result;
    result.unreadMeshes = reader.FindMissing().count;
    if (source.Value().IsEmpty()) {
        result.problem = BoundsCopyProblem::NothingToCopy;
        return CopyResult::Success(result);
    }

    if (request.keepsOwnBounds && own.Value().IsEmpty()) {
        result.problem = BoundsCopyProblem::NoOwnBounds;
        return CopyResult::Success(result);
    }

    const Vec3d half = source.Value().Size() * 0.5;
    const Vec3d extent(ThickenedExtent(half.x), ThickenedExtent(half.y), ThickenedExtent(half.z));
    const Vec3d center = rotation.RotateVector((source.Value().min + source.Value().max) * 0.5);

    // 자기 상자(로컬)의 가운데와 반 크기다. 로컬 상자 = 크기를 뺀 공간의 상자 ÷ 배율이다.
    Vec3d ownCenter = Vec3d::Zero();
    Vec3d ownExtent = Vec3d::One();
    if (request.keepsOwnBounds) {
        const Vec3d measuredCenter = (own.Value().min + own.Value().max) * 0.5;
        const Vec3d measuredExtent = own.Value().Size() * 0.5;
        ownCenter = Vec3d(Unscaled(measuredCenter.x, scale.x), Unscaled(measuredCenter.y, scale.y),
                          Unscaled(measuredCenter.z, scale.z));
        ownExtent = Vec3d(UnscaledExtent(measuredExtent.x, scale.x),
                          UnscaledExtent(measuredExtent.y, scale.y),
                          UnscaledExtent(measuredExtent.z, scale.z));
    }

    const Vec3d wanted(CopiedScale(request.copies[0], scale.x, extent.x, ownExtent.x),
                       CopiedScale(request.copies[1], scale.y, extent.y, ownExtent.y),
                       CopiedScale(request.copies[2], scale.z, extent.z, ownExtent.z));
    const Transform target(rotation, center - rotation.RotateVector(wanted * ownCenter), wanted);
    auto relative = world.With<SceneComponent>(request.ownRoot, [&](SceneComponent& root) noexcept {
        return root.TryRelativeTransformForWorld(target);
    });
    if (!relative) {
        result.problem = BoundsCopyProblem::ParentPlacement;
        return CopyResult::Success(result);
    }

    if (auto written = EditRelativeTransform(world, request.ownRoot, relative.Value()); !written) {
        return CopyResult::Failure(written.Error());
    }

    return CopyResult::Success(result);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
