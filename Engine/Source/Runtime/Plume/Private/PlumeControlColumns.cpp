#include <Plume/PlumeControlColumns.h>

namespace rocks {

namespace {

constexpr StringView ControlNameSeparator = ".";

// name이 `<emitterName>.`로 시작하는가(대소문자 무시).
bool ControlEmitterOwns(StringView name, StringView emitterName) noexcept {
    const usize length = emitterName.ByteCount();
    return name.ByteCount() > length && name.StartsWith(emitterName) &&
           name.SliceBytes(length, ControlNameSeparator.ByteCount()) == ControlNameSeparator;
}

} // namespace

int32 PlumeFindSystemStateColumn(const PlumeDataSetLayout& layout, PlumeTypeId stateType) noexcept {
    auto variable = layout.FindVariable(PlumeSystemExecutionStateName);
    if (!variable || layout.Variable(variable.Value()).type != stateType) {
        return PlumeNoControlColumn;
    }

    return variable.Value();
}

int32 PlumeFindEmitterStateColumn(const PlumeDataSetLayout& layout, StringView emitterName,
                                  PlumeTypeId stateType) noexcept {
    const usize length = emitterName.ByteCount() + PlumeExecutionStateSuffix.ByteCount();
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        if (variable.name.ByteCount() == length && ControlEmitterOwns(variable.name, emitterName) &&
            variable.name.EndsWith(PlumeExecutionStateSuffix)) {
            return variable.type == stateType ? index : PlumeNoControlColumn;
        }
    }

    return PlumeNoControlColumn;
}

Result<void> PlumeCollectSpawnInfoColumns(const PlumeDataSetLayout& layout, StringView emitterName,
                                          PlumeTypeId spawnInfoType, Array<int32>& out) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        if (variable.type == spawnInfoType && ControlEmitterOwns(variable.name, emitterName)) {
            if (auto pushed = out.TryPushBack(index); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
