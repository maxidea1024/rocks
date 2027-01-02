#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Core/Math/Float16.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeSimulationPosition.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeTypeRegistry.h>

// 스크립트 입력 채우기 계획이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.5절).
namespace rocks {

namespace {

// uniform 성분 하나의 byte 수다.
constexpr usize ComponentBytes = sizeof(uint32);

// 타입 layout의 성분 수(float + int32 + half)다. layout이 없거나 데이터셋 타입이 아니면 없다.
const PlumeTypeLayout* SlotLayout(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->IsDataSetType() ? layout : nullptr;
}

uint32 LayoutComponents(const PlumeTypeLayout& layout) noexcept {
    return static_cast<uint32>(layout.floatOffsets.Size() + layout.int32Offsets.Size() +
                               layout.halfOffsets.Size());
}

bool IsRunEngineValue(PlumeEngineValue value) noexcept {
    return value == PlumeEngineValue::ExecutionCount ||
           value == PlumeEngineValue::EmitterTotalSpawnedParticles ||
           value == PlumeEngineValue::EmitterSpawnGroup ||
           value == PlumeEngineValue::EmitterSpawnInterval ||
           value == PlumeEngineValue::EmitterInterpSpawnStartDt;
}

// 이전 값 uniform의 짝(같은 근원의 지금 값 uniform — 이름은 PREV_ 뒤 글)의 첫 slot이다. 없거나
// slot 수가 다르면 false다(08.18.3절 — 결과 형식 결함).
bool FindPreviousPair(const PlumeCompiledScriptData& script,
                      const PlumeCompiledUniformData& uniform, uint32& pairFirst) noexcept {
    const StringView name = uniform.name.View();
    const usize prefix = PlumePreviousUniformPrefix.ByteCount();
    if (!name.StartsWith(PlumePreviousUniformPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const StringView pairName = name.SliceBytes(prefix, name.ByteCount() - prefix);
    for (const PlumeCompiledUniformData& pair : script.uniforms) {
        if (!pair.source.previous && pair.name.View() == pairName &&
            pair.source.kind == uniform.source.kind && pair.source.index == uniform.source.index &&
            pair.source.emitter == uniform.source.emitter && pair.type == uniform.type &&
            pair.slotCount == uniform.slotCount) {
            pairFirst = pair.firstSlot;
            return true;
        }
    }

    return false;
}

// 값 byte의 offset에서 4 byte를 읽는다. 범위 밖이면 0이다.
uint32 ReadWord(Span<const uint8> bytes, usize offset) noexcept {
    uint32 bits = 0;
    if (offset + ComponentBytes <= bytes.Size()) {
        platform::MemoryCopy(&bits, bytes.Data() + offset, ComponentBytes);
    }

    return bits;
}

// 저장소 값 byte의 성분 하나다(float → int32 → half 차례, half는 float32로 넓힘).
uint32 StoreComponentBits(const PlumeTypeLayout& layout, Span<const uint8> bytes,
                          uint32 component) noexcept {
    const usize floats = layout.floatOffsets.Size();
    const usize ints = layout.int32Offsets.Size();
    if (component < floats) {
        return ReadWord(bytes, layout.floatOffsets[component]);
    }

    if (component < floats + ints) {
        return ReadWord(bytes, layout.int32Offsets[component - floats]);
    }

    const usize half = component - floats - ints;
    if (half >= layout.halfOffsets.Size()) {
        return 0u;
    }

    const usize offset = layout.halfOffsets[half];
    if (offset + sizeof(uint16) > bytes.Size()) {
        return 0u;
    }

    uint16 halfBits = 0;
    platform::MemoryCopy(&halfBits, bytes.Data() + offset, sizeof(halfBits));
    return platform::BitCast<uint32>(Float16::FromBits(halfBits).ToFloat());
}

// 인스턴스 데이터셋 행의 성분 하나다(float → int32 → half 차례).
uint32 InstanceComponentBits(const PlumeDataSetVariable& variable,
                             const PlumeScriptInputSources& sources, uint32 component) noexcept {
    const ParticleBuffer* buffer = sources.instances;
    if (buffer == nullptr || sources.instanceRow < 0 ||
        sources.instanceRow >= buffer->InstanceCount()) {
        return 0u;
    }

    // 인스턴스 layout이 아닌 버퍼(열이 모자람)는 호출 결함이다.
    if (variable.floatStart + variable.floatCount > buffer->FloatColumns().Size() ||
        variable.int32Start + variable.int32Count > buffer->Int32Columns().Size() ||
        variable.halfStart + variable.halfCount > buffer->HalfColumns().Size()) {
        platform::Fatal("Plume input plan instance buffer does not match the instance layout");
    }

    const usize row = static_cast<usize>(sources.instanceRow);
    if (component < variable.floatCount) {
        return platform::BitCast<uint32>(
            buffer->FloatComponent(variable.floatStart + component)[row]);
    }

    if (component < variable.floatCount + variable.int32Count) {
        return static_cast<uint32>(
            buffer->Int32Component(variable.int32Start + component - variable.floatCount)[row]);
    }

    const uint32 half = component - variable.floatCount - variable.int32Count;
    if (half >= variable.halfCount) {
        return 0u;
    }

    const uint16 halfBits = buffer->HalfComponent(variable.halfStart + half)[row];
    return platform::BitCast<uint32>(Float16::FromBits(halfBits).ToFloat());
}

// User 값 성분이다. 없거나 타입이 다르면 0이고 인스턴스마다 이름 하나에 경고 한 번이다.
uint32 UserComponentBits(const PlumeScriptInputItem& item, const PlumeCompiledSystemData* data,
                         const PlumeScriptInputSources& sources, uint32 component) noexcept {
    const usize index = static_cast<usize>(item.index);
    const int32 storeIndex = index < sources.userIndices.Size() ? sources.userIndices[index] : -1;
    const PlumeParameterStore* users = sources.users;
    const bool found = users != nullptr && storeIndex >= 0 && storeIndex < users->Count();
    const bool typeMatches = found && users->TypeAt(storeIndex) == item.type;
    const PlumeTypeLayout* layout = SlotLayout(item.type);
    if (typeMatches && layout != nullptr) {
        return StoreComponentBits(*layout, users->ValueAt(storeIndex), component);
    }

    if (index < sources.userWarnings.Size() && sources.userWarnings[index] == PlumeUserNotWarned) {
        sources.userWarnings[index] = PlumeUserWarned;
        const StringView name = data != nullptr && index < data->userNames.Size()
                                    ? data->userNames[index].View()
                                    : StringView("?");
        if (found) {
            Log::Warning(LogPlume, "User parameter {Name} has a different type; using 0", name);
        } else {
            Log::Warning(LogPlume, "User parameter {Name} is missing; using 0", name);
        }
    }

    return 0u;
}

// 컬렉션 값 성분이다(Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md
// 12.12.6절). Plain은 User와 같은 성분 규칙, Position은 World 값에서 tile 원점을 뺀 float 셋이다.
uint32 CollectionComponentBits(const PlumeScriptInputItem& item,
                               const PlumeScriptInputSources& sources, uint32 component) noexcept {
    const usize index = static_cast<usize>(item.index);
    if (index >= sources.collectionReads.Size()) {
        platform::Fatal("Plume input plan reads a parameter collection that is not bound");
    }

    const PlumeCollectionRead& read = sources.collectionReads[index];
    if (read.store < 0 || static_cast<usize>(read.store) >= sources.collections.Size()) {
        platform::Fatal("Plume input plan collection source is missing");
    }

    const Span<const uint8> bytes = sources.collections[static_cast<usize>(read.store)].bytes;
    if (read.form == PlumeCollectionValueForm::Position) {
        double world[3] = {};
        if (read.offset + sizeof(world) > bytes.Size()) {
            platform::Fatal("Plume input plan collection source is too small");
        }

        platform::MemoryCopy(world, bytes.Data() + read.offset, sizeof(world));
        const Vec3 local =
            PlumeSimulationPosition(Vec3d(world[0], world[1], world[2]), sources.tileOrigin);
        const float components[3] = {local.x, local.y, local.z};
        return component < 3 ? platform::BitCast<uint32>(components[component]) : 0u;
    }

    const PlumeTypeLayout* layout = SlotLayout(item.type);
    if (layout == nullptr || read.offset + layout->valueBytes > bytes.Size()) {
        platform::Fatal("Plume input plan collection source is too small");
    }

    return StoreComponentBits(*layout, bytes.Slice(read.offset, layout->valueBytes), component);
}

// 매개변수 성분 component의 열이다(성분 차례 float → int32 → half, 넓힌 half는 그 변수 float 열
// 끝 — PlumeHalfColumns::Float). int32 열이면 참이다.
bool ParameterComponentColumn(const PlumeScriptInputItem& item, const PlumeDataSetVariable& column,
                              uint32 component, uint32& index) noexcept {
    const PlumeTypeLayout* layout = SlotLayout(item.type);
    const uint32 typeFloats =
        layout != nullptr ? static_cast<uint32>(layout->floatOffsets.Size()) : column.floatCount;
    if (component < typeFloats) {
        index = column.floatStart + component;
        return false;
    }

    if (component < typeFloats + column.int32Count) {
        index = column.int32Start + component - typeFloats;
        return true;
    }

    index = column.floatStart + component - column.int32Count;
    return false;
}

// Collection 근원 원소 검사다(형식 표 번호 범위와 타입 layout 성분 수 — User 검사와 같다).
// double·객체 타입은 스크립트가 읽지 못한다(데이터셋 타입이 아님 — TypeMismatch).
Result<void> CheckCollectionItem(const PlumeCompiledSystemData& data, int32 index, PlumeTypeId type,
                                 uint32 components) noexcept {
    if (index < 0 || static_cast<usize>(index) >= data.collectionParameters.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const PlumeTypeLayout* layout = SlotLayout(type);
    if (layout == nullptr || LayoutComponents(*layout) != components ||
        data.collectionParameters[static_cast<usize>(index)].type != type) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<void>::Success();
}

} // namespace

PlumeScriptInputPlan::PlumeScriptInputPlan() noexcept
    : uniforms_(detail::PlumeAllocator()), parameters_(detail::PlumeAllocator()),
      runUniforms_(detail::PlumeAllocator()), parameterColumns_(detail::PlumeAllocator()) {
}

Result<PlumeScriptInputPlan> PlumeScriptInputPlan::Build(const PlumeCompiledScriptData& script,
                                                         const PlumeCompiledSystemData& data,
                                                         int32 scriptEmitter) noexcept {
    using PlanResult = Result<PlumeScriptInputPlan>;
    PlumeScriptInputPlan plan;
    plan.uniformCount_ = script.stats.uniformCount;
    plan.systemStage_ = scriptEmitter < 0;
    plan.data_ = &data;
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    for (const PlumeCompiledUniformData& uniform : script.uniforms) {
        if (uniform.firstSlot > plan.uniformCount_ ||
            uniform.slotCount > plan.uniformCount_ - uniform.firstSlot) {
            return PlanResult::Failure(ErrorCode::CorruptData);
        }

        PlumeScriptInputItem item;
        item.kind = uniform.source.kind;
        item.first = uniform.firstSlot;
        item.count = uniform.slotCount;
        item.index = uniform.source.index;
        item.emitter = uniform.source.emitter >= 0 ? uniform.source.emitter : scriptEmitter;
        item.type = uniform.type;
        item.previous = uniform.source.previous;
        const usize index = static_cast<usize>(uniform.source.index);
        const bool indexed = uniform.source.index >= 0;
        // 이전 값 원소(08.18.4절): 보간 생성 스크립트의
        // Engine·User·InstanceAttribute·Collection만이고, Engine이 아니면 짝 uniform이 있어야
        // 한다(이미터 이전 uniform 사본에서 그 slot을 읽는다).
        if (item.previous) {
            const bool allowed = item.kind == PlumeUniformSourceKind::Engine ||
                                 item.kind == PlumeUniformSourceKind::User ||
                                 item.kind == PlumeUniformSourceKind::InstanceAttribute ||
                                 item.kind == PlumeUniformSourceKind::Collection;
            if (script.role != PlumeScriptRole::ParticleSpawnInterpolated || !allowed) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            if (item.kind != PlumeUniformSourceKind::Engine) {
                if (!FindPreviousPair(script, uniform, item.pairFirst)) {
                    return PlanResult::Failure(ErrorCode::CorruptData);
                }

                plan.previousCopies_ = true;
            }
        }

        switch (item.kind) {
        case PlumeUniformSourceKind::InstanceAttribute: {
            if (!indexed || uniform.source.index >= data.instanceLayout.VariableCount()) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            const PlumeDataSetVariable variable =
                data.instanceLayout.Variable(uniform.source.index);
            if (variable.floatCount + variable.int32Count + variable.halfCount !=
                uniform.slotCount) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            break;
        }
        case PlumeUniformSourceKind::Engine: {
            if (!indexed || index >= constants.Size()) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            auto value = PlumeFindEngineValue(constants[index].name);
            if (!value) {
                return PlanResult::Failure(ErrorCode::Unsupported);
            }

            item.engineValue = value.Value();
            if (IsRunEngineValue(item.engineValue) && !item.previous &&
                !plan.runUniforms_.TryPushBack(static_cast<uint32>(plan.uniforms_.Size()))) {
                return PlanResult::Failure(ErrorCode::OutOfMemory);
            }

            break;
        }
        case PlumeUniformSourceKind::User: {
            if (!indexed || index >= data.userNames.Size()) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            const PlumeTypeLayout* layout = SlotLayout(uniform.type);
            if (layout == nullptr || LayoutComponents(*layout) != uniform.slotCount) {
                return PlanResult::Failure(ErrorCode::TypeMismatch);
            }

            break;
        }
        case PlumeUniformSourceKind::LiveConstant:
            if (!indexed || index >= data.liveConstants.Size() ||
                data.liveConstants[index].value.Size() != uniform.slotCount * ComponentBytes) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            break;
        case PlumeUniformSourceKind::Unbound:
            break;
        case PlumeUniformSourceKind::Collection:
            if (auto checked = CheckCollectionItem(data, uniform.source.index, uniform.type,
                                                   uniform.slotCount);
                !checked) {
                return PlanResult::Failure(checked.Error());
            }

            break;
        default:
            return PlanResult::Failure(ErrorCode::CorruptData);
        }

        if (!plan.uniforms_.TryPushBack(item)) {
            return PlanResult::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (script.parameters.Size() != static_cast<usize>(script.parameterLayout.VariableCount())) {
        return PlanResult::Failure(ErrorCode::CorruptData);
    }

    for (usize parameterIndex = 0; parameterIndex < script.parameters.Size(); ++parameterIndex) {
        const PlumeCompiledParameterData& parameter = script.parameters[parameterIndex];
        PlumeDataSetVariable column =
            script.parameterLayout.Variable(static_cast<int32>(parameterIndex));
        column.name = StringView();
        if (column.halfCount != 0) {
            return PlanResult::Failure(ErrorCode::CorruptData);
        }

        PlumeScriptInputItem item;
        item.kind = parameter.source.kind;
        item.first = static_cast<uint32>(parameterIndex);
        item.count = column.floatCount + column.int32Count;
        item.index = parameter.source.index;
        item.emitter = parameter.source.emitter >= 0 ? parameter.source.emitter : scriptEmitter;
        item.type = parameter.type;
        const usize index = static_cast<usize>(parameter.source.index);
        const bool indexed = parameter.source.index >= 0;
        switch (item.kind) {
        case PlumeUniformSourceKind::Engine: {
            if (!indexed || index >= constants.Size()) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            auto value = PlumeFindEngineValue(constants[index].name);
            if (!value) {
                return PlanResult::Failure(ErrorCode::Unsupported);
            }

            item.engineValue = value.Value();
            break;
        }
        case PlumeUniformSourceKind::User: {
            if (!indexed || index >= data.userNames.Size()) {
                return PlanResult::Failure(ErrorCode::CorruptData);
            }

            // half 성분은 float 열로 넓힌다(PUD548 — 열 수는 타입 성분 수와 같다).
            const PlumeTypeLayout* layout = SlotLayout(parameter.type);
            if (layout == nullptr || LayoutComponents(*layout) != item.count) {
                return PlanResult::Failure(ErrorCode::TypeMismatch);
            }

            break;
        }
        case PlumeUniformSourceKind::Collection:
            if (auto checked =
                    CheckCollectionItem(data, parameter.source.index, parameter.type, item.count);
                !checked) {
                return PlanResult::Failure(checked.Error());
            }

            break;
        case PlumeUniformSourceKind::Unbound:
            break;
        default:
            return PlanResult::Failure(ErrorCode::CorruptData);
        }

        if (!plan.parameters_.TryPushBack(item) || !plan.parameterColumns_.TryPushBack(column)) {
            return PlanResult::Failure(ErrorCode::OutOfMemory);
        }
    }

    return PlanResult::Success(Move(plan));
}

void PlumeScriptInputPlan::FillConstants(Span<uint32> uniforms) const noexcept {
    if (uniforms.Size() < uniformCount_) {
        platform::Fatal("Plume input plan uniform span is too small");
    }

    for (const PlumeScriptInputItem& item : uniforms_) {
        if (item.kind != PlumeUniformSourceKind::LiveConstant) {
            continue;
        }

        const Span<const uint8> value =
            data_->liveConstants[static_cast<usize>(item.index)].value.View();
        for (uint32 component = 0; component < item.count; ++component) {
            uniforms[item.first + component] = ReadWord(value, component * ComponentBytes);
        }
    }
}

void PlumeScriptInputPlan::FillUniforms(Span<uint32> uniforms,
                                        const PlumeScriptInputSources& sources) const noexcept {
    if (uniforms.Size() < uniformCount_) {
        platform::Fatal("Plume input plan uniform span is too small");
    }

    for (const PlumeScriptInputItem& item : uniforms_) {
        // 즉시 상수는 FillConstants, 엔진이 아닌 이전 값은 FillPreviousCopies가 쓴다.
        if (item.kind == PlumeUniformSourceKind::LiveConstant ||
            (item.previous && item.kind != PlumeUniformSourceKind::Engine)) {
            continue;
        }

        if (item.previous && sources.previousFrame == nullptr) {
            platform::Fatal("Plume input plan needs the previous engine frame");
        }

        const PlumeEngineValueContext context{item.previous ? sources.previousFrame : sources.frame,
                                              item.emitter, systemStage_};
        const PlumeDataSetVariable variable = item.kind == PlumeUniformSourceKind::InstanceAttribute
                                                  ? data_->instanceLayout.Variable(item.index)
                                                  : PlumeDataSetVariable{};
        for (uint32 component = 0; component < item.count; ++component) {
            uint32 bits = 0;
            switch (item.kind) {
            case PlumeUniformSourceKind::InstanceAttribute:
                bits = InstanceComponentBits(variable, sources, component);
                break;
            case PlumeUniformSourceKind::Engine:
                bits = PlumeEngineValueBits(item.engineValue, context, component);
                break;
            case PlumeUniformSourceKind::User:
                bits = UserComponentBits(item, data_, sources, component);
                break;
            case PlumeUniformSourceKind::Collection:
                bits = CollectionComponentBits(item, sources, component);
                break;
            default:
                break;
            }

            uniforms[item.first + component] = bits;
        }
    }
}

void PlumeScriptInputPlan::RefillRunUniforms(Span<uint32> uniforms,
                                             const PlumeEngineFrame& frame) const noexcept {
    if (uniforms.Size() < uniformCount_) {
        platform::Fatal("Plume input plan uniform span is too small");
    }

    for (const uint32 itemIndex : runUniforms_) {
        const PlumeScriptInputItem& item = uniforms_[itemIndex];
        const PlumeEngineValueContext context{&frame, item.emitter, systemStage_};
        for (uint32 component = 0; component < item.count; ++component) {
            uniforms[item.first + component] =
                PlumeEngineValueBits(item.engineValue, context, component);
        }
    }
}

void PlumeScriptInputPlan::FillPreviousCopies(Span<uint32> uniforms,
                                              Span<const uint32> previous) const noexcept {
    if (uniforms.Size() < uniformCount_ || (previousCopies_ && previous.Size() < uniformCount_)) {
        platform::Fatal("Plume input plan uniform span is too small");
    }

    for (const PlumeScriptInputItem& item : uniforms_) {
        if (!item.previous || item.kind == PlumeUniformSourceKind::Engine) {
            continue;
        }

        for (uint32 component = 0; component < item.count; ++component) {
            uniforms[item.first + component] = previous[item.pairFirst + component];
        }
    }
}

void PlumeScriptInputPlan::ShiftPreviousPositions(Span<uint32> previous,
                                                  const Vec3& shift) const noexcept {
    if (!previousCopies_) {
        return;
    }

    if (previous.Size() < uniformCount_) {
        platform::Fatal("Plume input plan previous uniform span is too small");
    }

    const float components[3] = {shift.x, shift.y, shift.z};
    for (const PlumeScriptInputItem& item : uniforms_) {
        const bool moves = item.kind == PlumeUniformSourceKind::User ||
                           item.kind == PlumeUniformSourceKind::Collection;
        if (!item.previous || !moves || item.type != PlumeTypes::Position) {
            continue;
        }

        for (uint32 component = 0; component < item.count && component < 3; ++component) {
            uint32& slot = previous[item.pairFirst + component];
            slot =
                platform::BitCast<uint32>(platform::BitCast<float>(slot) + components[component]);
        }
    }
}

bool PlumeScriptInputPlan::HasPreviousCopies() const noexcept {
    return previousCopies_;
}

void PlumeScriptInputPlan::FillParameterRow(Span<float* const> floatColumns,
                                            Span<int32* const> int32Columns, usize row,
                                            const PlumeScriptInputSources& sources) const noexcept {
    for (usize index = 0; index < parameters_.Size(); ++index) {
        const PlumeScriptInputItem& item = parameters_[index];
        const PlumeDataSetVariable& column = parameterColumns_[index];
        if (column.floatStart + column.floatCount > floatColumns.Size() ||
            column.int32Start + column.int32Count > int32Columns.Size()) {
            platform::Fatal("Plume input plan parameter columns are too few");
        }

        const PlumeEngineValueContext context{sources.frame, item.emitter, systemStage_};
        for (uint32 component = 0; component < item.count; ++component) {
            uint32 bits = 0;
            if (item.kind == PlumeUniformSourceKind::Engine) {
                bits = PlumeEngineValueBits(item.engineValue, context, component);
            } else if (item.kind == PlumeUniformSourceKind::User) {
                bits = UserComponentBits(item, data_, sources, component);
            } else if (item.kind == PlumeUniformSourceKind::Collection) {
                bits = CollectionComponentBits(item, sources, component);
            }

            uint32 at = 0;
            if (ParameterComponentColumn(item, column, component, at)) {
                int32Columns[at][row] = static_cast<int32>(bits);
            } else {
                floatColumns[at][row] = platform::BitCast<float>(bits);
            }
        }
    }
}

uint32 PlumeScriptInputPlan::UniformCount() const noexcept {
    return uniformCount_;
}

Span<const PlumeScriptInputItem> PlumeScriptInputPlan::Uniforms() const noexcept {
    return uniforms_.View();
}

Span<const PlumeScriptInputItem> PlumeScriptInputPlan::Parameters() const noexcept {
    return parameters_.View();
}

void PlumeResolveUserIndices(const PlumeCompiledSystemData& data, const PlumeParameterStore& users,
                             Span<int32> out) noexcept {
    if (out.Size() != data.userNames.Size()) {
        platform::Fatal("Plume user index span differs from the user name count");
    }

    for (usize index = 0; index < out.Size(); ++index) {
        auto found = users.FindIndex(data.userNames[index].View());
        out[index] = found ? found.Value() : -1;
    }
}

} // namespace rocks
