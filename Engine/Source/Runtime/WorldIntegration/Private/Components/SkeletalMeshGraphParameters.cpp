#include "SkeletalMeshGraphPlayback.h"

#include "SkinnedMeshNameText.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationParameterState.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// 게임이 준 파라미터 값이다(Docs/Design/AnimationGraph 15.4, 19.8절). 주 그래프의 이름은 values_로
// 갱신마다 넣고, 부르는 노드를 지나는 경로는 바뀔 때와 레이어를 넣을 때 인스턴스에 넣는다.
namespace rocks {

namespace skeletal_mesh_graph_parameters {

constexpr LogCategory LogSkeletalMeshGraphParameters{
    "WorldIntegration.SkeletalMeshGraphParameters"};

void ReportUnusedParameter(AssetId graph, const SkinnedMeshShared& mesh, Name name,
                           ErrorCode reason) noexcept {
    Log::Warning(LogSkeletalMeshGraphParameters,
                 "Animation graph {Asset} does not use the value given to parameter {Name}: "
                 "{Error}",
                 graph, MeshNameText(mesh, name).View(), ErrorCodeName(reason));
}

// 편집이 이름이 같은 시작 값을 둘 만들 수 있다. 재생처럼 뒤의 것을 쓴다.
const AnimationGraphParameterValue* Find(Span<const AnimationGraphParameterValue> values,
                                         Name name) noexcept {
    for (usize index = values.Size(); index-- > 0;) {
        if (values[index].name == name) {
            return &values[index];
        }
    }

    return nullptr;
}

// 이름과 타입이 함께 같은 값이다. 없으면 nullptr이다.
const AnimationGraphParameterValue* FindTyped(Span<const AnimationGraphParameterValue> values,
                                              Name name, AnimationValueType type) noexcept {
    for (const AnimationGraphParameterValue& value : values) {
        if (value.name == name && value.type == type) {
            return &value;
        }
    }

    return nullptr;
}

// 자료만 보고 찾은 파라미터다.
struct DeclaredParameter {
    // 레이어 안의 것이다. 있는지는 인스턴스만 안다. 그때 아래는 뜻이 없다.
    bool passesLayer = false;
    // 부르는 그래프의 것이다.
    bool isCalled = false;
    // 부르는 노드의 핀이 정한다.
    bool isGivenByCaller = false;
    const AnimationProgramParameter* parameter = nullptr;
    uint32 index = 0;
};

bool GivesParameter(const AnimationCallSettings& caller, Name name) noexcept {
    for (const AnimationCallValue& given : caller.parameters) {
        if (given.name == name) {
            return true;
        }
    }

    return false;
}

// 이름이나 경로가 path이고 타입이 맞는 선언이다. 오류: 없는 이름 NotFound, 다른 타입 TypeMismatch.
Result<DeclaredParameter> FindDeclared(const AnimationGraphData& main, Name path, StringView root,
                                       AnimationValueType type) noexcept {
    using Found = Result<DeclaredParameter>;
    DeclaredParameter found;
    const AnimationGraphProgram* program = main.program.Get();
    found.index = program->FindParameter(path);
    if (found.index == program->Parameters().Size()) {
        // 주 그래프의 이름이 아니면 경로다. 이름에는 경로의 구분자가 없다.
        auto target = ResolveAnimationPath(main, path, root);
        if (!target) {
            return Found::Failure(target.Error());
        }

        if (target.Value().passesLayer) {
            found.passesLayer = true;
            return Found::Success(found);
        }

        program = target.Value().graph->program.Get();
        found.index = program->FindParameter(target.Value().name);
        if (found.index == program->Parameters().Size()) {
            return Found::Failure(ErrorCode::NotFound);
        }

        found.isCalled = target.Value().caller != nullptr;
        found.isGivenByCaller =
            found.isCalled && GivesParameter(*target.Value().caller, target.Value().name);
    }

    found.parameter = &program->Parameters()[found.index];
    return found.parameter->type == type ? Found::Success(found)
                                         : Found::Failure(ErrorCode::TypeMismatch);
}

// 밖에서 줄 수 있는 선언이다. 오류: FindDeclared의 오류, 부르는 노드의 핀이 정하면 Unsupported.
Result<DeclaredParameter> FindWritable(const AnimationGraphData& main, StringView root,
                                       const AnimationGraphParameterValue& value) noexcept {
    auto found = FindDeclared(main, value.name, root, value.type);
    return found && found.Value().isGivenByCaller
               ? Result<DeclaredParameter>::Failure(ErrorCode::Unsupported)
               : Move(found);
}

// 실행 중의 값에서 이름의 원문은 되찾을 수 없다. 그때 비어 있다.
Optional<AnimationGraphValue> ToGraphValue(AnimationValueType type,
                                           AnimationValueSlot slot) noexcept {
    AnimationGraphValue value;
    switch (type) {
    case AnimationValueType::Bool:
        value.boolValue = slot.AsBool();
        return Optional<AnimationGraphValue>(value);
    case AnimationValueType::Int:
        value.intValue = slot.AsInt();
        return Optional<AnimationGraphValue>(value);
    case AnimationValueType::Float:
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        value.x = slot.Component(0);
        value.y = slot.Component(1);
        value.z = slot.Component(2);
        return Optional<AnimationGraphValue>(value);
    case AnimationValueType::Name:
        return NullOpt;
    }

    return NullOpt;
}

} // namespace skeletal_mesh_graph_parameters

bool SkeletalMeshGraphPlayback::DeclaresParameter(Name name) const noexcept {
    return data_ && data_->program->FindParameter(name) != data_->program->Parameters().Size();
}

bool SkeletalMeshGraphPlayback::OwnsInitial(Name name) const noexcept {
    return IsPostProcessAnimationPath(data_->program->Names(), name) ==
           (role_ == SkeletalMeshGraphRole::PostProcess);
}

Result<void>
SkeletalMeshGraphPlayback::SetParameter(const AnimationGraphParameterValue& value) noexcept {
    using namespace skeletal_mesh_graph_parameters;
    DeclaredParameter declared;
    if (data_) {
        auto found = FindWritable(*data_, PathRoot(), value);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        declared = found.Value();
    }

    // 인스턴스에 넣은 뒤에 기억하지 못하는 일이 없게 자리를 먼저 잡는다.
    if (auto reserved = given_.TryReserve(given_.Size() + 1); !reserved) {
        return reserved;
    }

    if (IsPlaying()) {
        const AnimationValueSlot slot = MakeAnimationValueSlot(value.type, value.value);
        if (declared.passesLayer || declared.isCalled) {
            const auto set = Instance().SetParameter(value.name, value.type, slot);
            // 로드하고 있는 레이어가 들어오면 생기거나 타입이 맞을 수 있다.
            const bool canWait =
                !set && declared.passesLayer &&
                (set.Error() == ErrorCode::NotFound ||
                 (set.Error() == ErrorCode::TypeMismatch && IsLayerWaitingAround(value.name)));
            if (!set && !canWait) {
                return Result<void>::Failure(set.Error());
            }
        } else {
            values_[declared.index] = slot;
        }
    }

    for (AnimationGraphParameterValue& given : given_) {
        if (given.name == value.name) {
            given = value;
            return Result<void>::Success();
        }
    }

    return given_.TryPushBack(value);
}

Optional<AnimationGraphValue> SkeletalMeshGraphPlayback::FindParameter(
    Name name, AnimationValueType type,
    Span<const AnimationGraphParameterValue> initial) const noexcept {
    using namespace skeletal_mesh_graph_parameters;
    const AnimationGraphParameterValue* const given = Find(given_.View(), name);
    const AnimationGraphParameterValue* const debugged = FindTyped(DebugValues(), name, type);
    // 재생 중에 바꾼 목록은 다음에 시작할 때 쓴다.
    const AnimationGraphParameterValue* const started =
        Find(IsPlaying() ? startValues_.View() : initial, name);
    if (!data_) {
        const AnimationGraphParameterValue* const kept = debugged != nullptr ? debugged : started;
        const AnimationGraphParameterValue* const found = given != nullptr ? given : kept;
        return found != nullptr && found->type == type ? Optional<AnimationGraphValue>(found->value)
                                                       : NullOpt;
    }

    const auto declared = FindDeclared(*data_, name, PathRoot(), type);
    if (!declared) {
        return NullOpt;
    }

    Optional<AnimationGraphValue> defaultValue;
    const bool passesLayer = declared.Value().passesLayer;
    if (!passesLayer && !declared.Value().isGivenByCaller) {
        defaultValue.Emplace(declared.Value().parameter->defaultValue);
    } else if (IsPlaying()) {
        const auto running = Instance().Parameter(name, type);
        if (running && running.Value().isGivenByCaller) {
            return ToGraphValue(type, running.Value().value);
        }

        if (running) {
            defaultValue.Emplace(running.Value().defaultValue);
        } else if (running.Error() != ErrorCode::NotFound) {
            return NullOpt;
        }
    } else if (!passesLayer) {
        // 핀이 정하는 값은 재생해야 생긴다.
        return NullOpt;
    }

    // 선언과 타입이 다른 값은 쓰이지 않는다.
    const AnimationGraphParameterValue* const candidates[] = {given, debugged, started};
    for (const AnimationGraphParameterValue* found : candidates) {
        if (found != nullptr && found->type == type) {
            return Optional<AnimationGraphValue>(found->value);
        }
    }

    return defaultValue;
}

void SkeletalMeshGraphPlayback::ForgetParameters() noexcept {
    given_.Clear();
#if ROCKS_WITH_EDITOR_DATA
    debugValues_.Clear();
#endif
    reportedPaths_.Clear();
}

Span<const AnimationGraphParameterValue> SkeletalMeshGraphPlayback::DebugValues() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return debugValues_.View();
#else
    return {};
#endif
}

#if ROCKS_WITH_EDITOR_DATA
void SkeletalMeshGraphPlayback::ReplaceParameters(Array<AnimationGraphParameterValue>&& values,
                                                  const SkinnedMeshShared* mesh) noexcept {
    using namespace skeletal_mesh_graph_parameters;
    if (IsPlaying()) {
        // 부르는 그래프와 레이어 안의 값은 인스턴스에만 있다. 새 목록에 없을 수 있으므로 되돌린다.
        const Span<const AnimationGraphParameterValue> lists[] = {given_.View(), DebugValues()};
        for (const Span<const AnimationGraphParameterValue> old : lists) {
            for (const AnimationGraphParameterValue& value : old) {
                const auto declared = FindWritable(*data_, PathRoot(), value);
                if (declared && (declared.Value().passesLayer || declared.Value().isCalled)) {
                    // 지금 레이어에 없는 것은 되돌릴 것도 없다.
                    (void)Instance().ResetParameter(value.name, value.type);
                }
            }
        }
    }

    given_.Clear();
    debugValues_ = Move(values);
    if (!IsPlaying()) {
        return;
    }

    ROCKS_ASSERT(mesh != nullptr);
    const Span<const AnimationValueSlot> defaults = data_->program->ParameterDefaults();
    for (usize index = 0; index < defaults.Size(); ++index) {
        values_[index] = defaults[index];
    }

    FillDeclared(startValues_.View());
    FillDeclared(DebugValues());
    ApplyPathParameters(*mesh);
}
#endif

void SkeletalMeshGraphPlayback::FillDeclared(
    Span<const AnimationGraphParameterValue> values) noexcept {
    using namespace skeletal_mesh_graph_parameters;
    for (const AnimationGraphParameterValue& value : values) {
        const auto declared = FindWritable(*data_, PathRoot(), value);
        // 경로로 준 값은 ApplyPathParameters가 넣는다.
        if (declared && !declared.Value().passesLayer && !declared.Value().isCalled) {
            values_[declared.Value().index] = MakeAnimationValueSlot(value.type, value.value);
        }
    }
}

Result<void> SkeletalMeshGraphPlayback::FillParameters(
    const SkinnedMeshShared& mesh, Span<const AnimationGraphParameterValue> initial) noexcept {
    using namespace skeletal_mesh_graph_parameters;
    values_.Clear();
    if (auto filled = values_.TryAppend(data_->program->ParameterDefaults()); !filled) {
        return filled;
    }

    startValues_.Clear();
    for (const AnimationGraphParameterValue& value : initial) {
        if (!OwnsInitial(value.name)) {
            continue;
        }

        if (auto kept = startValues_.TryPushBack(value); !kept) {
            return kept;
        }
    }

    for (const AnimationGraphParameterValue& value : startValues_) {
        const auto declared = FindWritable(*data_, PathRoot(), value);
        if (!declared && reportsInitialParameters_) {
            ReportUnusedParameter(asset_, mesh, value.name, declared.Error());
        }
    }

    reportsInitialParameters_ = false;
    for (usize index = given_.Size(); index-- > 0;) {
        const AnimationGraphParameterValue& value = given_[index];
        const auto declared = FindWritable(*data_, PathRoot(), value);
        if (declared) {
            continue;
        }

        // 로드하기 전에 준 값이거나, 에셋의 앞 판에만 있던 것이다.
        ReportUnusedParameter(asset_, mesh, value.name, declared.Error());
        (void)given_.TryRemoveAtSwap(index);
    }

    // 뒤의 것이 앞의 것을 덮는다.
    FillDeclared(startValues_.View());
    FillDeclared(DebugValues());
    FillDeclared(given_.View());
    return Result<void>::Success();
}

void SkeletalMeshGraphPlayback::ApplyPathParameters(const SkinnedMeshShared& mesh) noexcept {
    using namespace skeletal_mesh_graph_parameters;
    const auto apply = [&](Span<const AnimationGraphParameterValue> values, bool reports) noexcept {
        for (const AnimationGraphParameterValue& value : values) {
            const auto declared = FindWritable(*data_, PathRoot(), value);
            if (!declared || !(declared.Value().passesLayer || declared.Value().isCalled)) {
                continue;
            }

            const auto set = Instance().SetParameter(
                value.name, value.type, MakeAnimationValueSlot(value.type, value.value));
            if (set || !reports || set.Error() == ErrorCode::NotFound ||
                reportedPaths_.Contains(value.name)) {
                continue;
            }

            // 적어 두지 못하면 다음에 한 번 더 알린다.
            (void)reportedPaths_.TryPushBack(value.name);
            ReportUnusedParameter(asset_, mesh, value.name, set.Error());
        }
    };
    // 뒤의 것이 앞의 것을 덮는다.
    apply(startValues_.View(), true);
    apply(DebugValues(), false);
    apply(given_.View(), true);
}

} // namespace rocks
