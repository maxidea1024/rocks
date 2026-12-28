#include "ExchangePoseRetargetTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/NumberText.h>
#include <Object/PropertyPath.h>
#include <Object/ValueText.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <stdio.h>

namespace rocks::exchange_retarget_test {

namespace exchange_pose_retarget_test_support {

constexpr double TextTolerance = 1e-5;
constexpr usize PathBytes = 96;

// object의 칸 field를 읽는다. 없는 칸이면 거짓이다.
bool ReadValue(RetargetAssetScene& scene, ObjectHandle object, StringView field,
               FieldValue& out) noexcept {
    PropertyPathBuffer path;
    const PathTarget target(object);
    return ParsePropertyPath(scene.registry, scene.access, target, field, path) &&
           PathRead(scene.registry, scene.access, target, path.View(), out);
}

Name NameOf(RetargetAssetScene& scene, ObjectHandle step) noexcept {
    FieldValue value(scene.env.allocator);
    return ReadValue(scene, step, "name", value) ? value.name : Name{};
}

int Length(StringView text) noexcept {
    return static_cast<int>(text.ByteCount());
}

} // namespace exchange_pose_retarget_test_support

void Attempt::Print(StringView title) const noexcept {
    using namespace exchange_pose_retarget_test_support;
    printf("    retargeter %.*s: ready %d error %d failure %d/%llu\n", Length(title), title.Data(),
           ready ? 1 : 0, static_cast<int>(error), static_cast<int>(failure.code),
           static_cast<unsigned long long>(failure.detail));
    for (const ExchangeSettingWarning& warning : retarget.Warnings()) {
        printf("      warning %d/%llu %.*s\n", static_cast<int>(warning.code),
               static_cast<unsigned long long>(warning.detail), Length(warning.key),
               warning.key.Data());
    }
}

bool Attempt::WriteTo(RetargetAssetScene& scene) noexcept {
    if (!Built()) {
        Print("write");
        return false;
    }

    Array<ExchangeRetargetRig> rigs(scene.env.allocator);
    if (!retarget.CollectRigs(rigs)) {
        return false;
    }

    for (ExchangeRetargetRig& rig : rigs) {
        rig.object = scene.assets[rig.id == SourceRigId ? RetargetAssetScene::SourcePackage
                                                        : RetargetAssetScene::TargetPackage];
    }

    return static_cast<bool>(retarget.Write(scene.registry, scene.access,
                                            scene.assets[RetargetAssetScene::RetargetPackage],
                                            rigs.View()));
}

ObjectHandle FindStep(RetargetAssetScene& scene, StringView name) noexcept {
    using namespace exchange_pose_retarget_test_support;
    if (name.IsEmpty()) {
        return scene.assets[RetargetAssetScene::RetargetPackage];
    }

    const Name wanted = scene.Intern(name);
    for (const ObjectHandle step : scene.Retarget().steps.View()) {
        if (NameOf(scene, step) == wanted) {
            return step;
        }

        const auto* ik = asset_test::Pointer<IkRetargetStepDefinition>(scene.registry, step);
        if (ik == nullptr) {
            continue;
        }

        for (const ObjectHandle goal : ik->goalSteps.View()) {
            if (NameOf(scene, goal) == wanted) {
                return goal;
            }
        }
    }

    return ObjectHandle{};
}

String FieldText(RetargetAssetScene& scene, ObjectHandle object, StringView field) noexcept {
    using namespace exchange_pose_retarget_test_support;
    String text(scene.env.allocator);
    StringBuilder<PathBytes> out(scene.env.allocator);
    FieldValue value(scene.env.allocator);
    if (!ReadValue(scene, object, field, value)) {
        return text;
    }

    switch (value.kind) {
    case ValueKind::Bool:
        out.Append(value.boolean ? "true" : "false");
        break;
    case ValueKind::Int32:
        out.AppendFormat("{}", value.signedInteger);
        break;
    case ValueKind::Float32:
        out.AppendFormat("{}", value.float32);
        break;
    case ValueKind::Float64:
        out.AppendFormat("{}", value.float64);
        break;
    case ValueKind::Name: {
        auto name = scene.body.names.Acquire(value.name);
        out.Append(name ? name.Value().View() : StringView());
        break;
    }
    case ValueKind::Enum: {
        auto lease = scene.registry.Types().AcquireValueType(value.type, TypeKind::Enum);
        const EnumeratorSchema* found =
            lease ? rocks::detail::FindEnumeratorByValue(lease.Value().Enum(), value.signedInteger)
                  : nullptr;
        if (found != nullptr) {
            const Span<const char> name = EffectiveToolName(*found);
            out.Append(StringView(name.Data(), name.Size()));
        }

        break;
    }
    default:
        break;
    }

    (void)text.TryAssign(out.View());
    return text;
}

String RowPath(RetargetAssetScene& scene, ObjectHandle step, StringView chain,
               StringView field) noexcept {
    using namespace exchange_pose_retarget_test_support;
    StringBuilder<PathBytes> path(scene.env.allocator);
    if (!chain.IsEmpty()) {
        const Name wanted = scene.Intern(chain);
        for (uint32 row = 0;; ++row) {
            path.Clear();
            path.AppendFormat("settings.chains[{}].chain", row);
            FieldValue value(scene.env.allocator);
            if (!ReadValue(scene, step, path.View(), value)) {
                path.Clear();
                break;
            }

            if (value.name == wanted) {
                path.Clear();
                path.AppendFormat("settings.chains[{}].", row);
                break;
            }
        }
    }

    path.Append(field);
    String text(scene.env.allocator);
    (void)text.TryAssign(path.View());
    return text;
}

bool SameText(StringView actual, StringView expected) noexcept {
    using namespace exchange_pose_retarget_test_support;
    auto left = TryParseDouble(actual);
    auto right = TryParseDouble(expected);
    return left && right ? math::Abs(left.Value() - right.Value()) <= TextTolerance
                         : actual == expected;
}

usize PrintIssues(RetargetAssetScene& scene) noexcept {
    const Array<PoseRetargetIssue> issues = scene.Issues();
    for (const PoseRetargetIssue& issue : issues) {
        StringBuilder<> text(scene.env.allocator);
        AppendPoseRetargetIssue(issue, text);
        printf("    issue: %.*s\n", static_cast<int>(text.View().ByteCount()), text.View().Data());
    }

    return issues.Size();
}

} // namespace rocks::exchange_retarget_test
