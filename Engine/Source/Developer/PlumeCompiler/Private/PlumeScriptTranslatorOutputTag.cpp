#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Math/Float16.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 컴파일 태그 노드(Plume.OutputTag)다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md PUD118 — UE
// UNiagaraNodeOutputTag::Compile·WriteCompilerTag·FindConstantValue).
namespace rocks::plume_compiler_detail {

namespace {

// bool 성분의 참 mask다(UE FNiagaraBool True = −1 — 데이터셋 bool 표현과 같다).
constexpr int32 OutputTagBoolTrue = -1;

} // namespace

bool PlumeScriptTranslator::LowerOutputTag(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeOutputTagNodeProperties>::Schema());
    auto editorOnly = reader ? reader.Value().ReadBool("editorOnly", false)
                             : Result<bool>::Failure(reader.Error());
    auto emitMessage = reader ? reader.Value().ReadBool("emitMessageOnFailure", true)
                              : Result<bool>::Failure(reader.Error());
    auto severity =
        reader ? reader.Value().ReadInteger("failureSeverity",
                                            static_cast<int64>(PlumeCompileSeverity::Display))
               : Result<int64>::Failure(reader.Error());
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (!editorOnly || !emitMessage || !severity ||
        severity.Value() < static_cast<int64>(PlumeCompileSeverity::Log) ||
        severity.Value() > static_cast<int64>(PlumeCompileSeverity::Error)) {
        const bool outOfMemory = (!reader && reader.Error() == ErrorCode::OutOfMemory) ||
                                 (!editorOnly && editorOnly.Error() == ErrorCode::OutOfMemory) ||
                                 (!emitMessage && emitMessage.Error() == ErrorCode::OutOfMemory) ||
                                 (!severity && severity.Error() == ErrorCode::OutOfMemory);
        outOfMemory_ = outOfMemory_ || outOfMemory;
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    // 맵 밖 입력마다 태그다(맵은 그대로 넘긴다 — UE Outputs.Add(맵 입력)).
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        const uint32 value = InputValue(node, pin.key, type);
        if (value == FrontNone || values_[value].IsError()) {
            continue;
        }

        NameLease pinLease;
        if (!WriteCompileTag(node, StringView(), NameText(pin.key, pinLease), pin.key, value,
                             editorOnly.Value(), emitMessage.Value(),
                             static_cast<PlumeCompileSeverity>(severity.Value()))) {
            return false;
        }
    }

    AddOutput(node, destPin_, map);
    return true;
}

bool PlumeScriptTranslator::WriteCompileTag(uint32 node, StringView prefix, StringView pinText,
                                            Name pin, uint32 value, bool editorOnly,
                                            bool emitMessage,
                                            PlumeCompileSeverity severity) noexcept {
    const Guid id = GraphNodeOf(node).id;
    PlumeCompileTag tag(allocator_);
    tag.type = values_[value].type;
    if (!prefix.IsEmpty()) {
        // 태그 생성 포트 함수는 "<CompilerTagKey>.<서명 입력 이름>"이다(key에 이미터 별칭이 이미
        // 있다 — Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절).
        if (!tag.name.TryAppend(prefix) || !tag.name.TryAppend(TranslatorNameSeparator)) {
            outOfMemory_ = true;
            return false;
        }
    } else {
        // 시스템·이미터 단계는 이미터 별칭이 붙는다(UE bIsSystemOrEmitterScript — 이미터마다 태그).
        const StringView emitter = frames_[nodes_[node].frame].emitter;
        if (instance_ && !emitter.IsEmpty() &&
            (!tag.name.TryAppend(emitter) || !tag.name.TryAppend(TranslatorNameSeparator))) {
            outOfMemory_ = true;
            return false;
        }
    }

    if (!tag.name.TryAppend(pinText)) {
        outOfMemory_ = true;
        return false;
    }

    bool found = false;
    if (!CompileTagValue(value, tag, found)) {
        outOfMemory_ = true;
        return false;
    }

    Array<PlumeCompileTag>& tags = editorOnly ? compileTagsEditorOnly_ : compileTags_;
    if (!found) {
        // 계산 값은 태그를 남기지 않고 앞의 같은 이름·타입 태그를 지운다(UE는 식 글로 태그를 남겨
        // 앞 상수를 가리고, 조회는 식 글을 값으로 읽지 못한다 — 9.19.3절 PUD338). 지운 이름은 보간
        // 생성 link가 생성 쪽 태그에도 적용한다.
        if (emitMessage) {
            ReportSeverityAt(PlumeCompileMessageCode::OutputTagNotConstant, severity, id, pin,
                             pinText, 0, 0);
        }

        return EraseCompileTag(tags, editorOnly ? compileTagsEditorOnlyErased_ : compileTagsErased_,
                               Move(tag));
    }

    // 같은 이름·타입은 마지막 값이 이긴다(UE FindTag — "Always use the latest output value").
    for (PlumeCompileTag& earlier : tags) {
        if (earlier.type == tag.type && earlier.name.View() == tag.name.View()) {
            earlier = Move(tag);
            return true;
        }
    }

    if (!tags.TryPushBack(Move(tag))) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::EraseCompileTag(Array<PlumeCompileTag>& tags,
                                            Array<PlumeCompileTag>& erased,
                                            PlumeCompileTag&& tag) noexcept {
    for (usize index = 0; index < tags.Size(); ++index) {
        if (tags[index].type == tag.type && tags[index].name.View() == tag.name.View()) {
            (void)tags.TryRemoveAt(index); // index는 범위 안이다
            break;
        }
    }

    for (const PlumeCompileTag& earlier : erased) {
        if (earlier.type == tag.type && earlier.name.View() == tag.name.View()) {
            return true;
        }
    }

    tag.value.Clear();
    tag.source.Clear();
    if (!erased.TryPushBack(Move(tag))) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::CompileTagValue(uint32 value, PlumeCompileTag& tag,
                                            bool& found) noexcept {
    found = false;
    const FrontValue& entry = values_[value];
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(entry.type);
    if (layout == nullptr) {
        return true;
    }

    // static 값은 컴파일 상수다(bool은 −1·0).
    if (entry.isStatic) {
        if (layout->int32Offsets.IsEmpty()) {
            return true;
        }

        if (!tag.value.TryResize(layout->valueBytes)) {
            return false;
        }

        const int32 bits = entry.type == PlumeTypes::Bool && entry.staticValue != 0
                               ? OutputTagBoolTrue
                               : entry.staticValue;
        platform::MemoryCopy(tag.value.Data() + layout->int32Offsets[0], &bits, sizeof(bits));
        found = true;
        return true;
    }

    // uniform 하나를 그대로 읽은 값이면 그 이름이다(즉시 상수·외부 상수 — UE FindConstantValue의
    // source chunk 이름).
    const Span<const PlumeIrValue> components = Components(value);
    for (usize index = 0; index < uniforms_.Size(); ++index) {
        const Span<const PlumeIrValue> uniform = Components(uniformValues_[index]);
        bool same = uniforms_[index].type == entry.type && uniform.Size() == components.Size();
        for (usize component = 0; same && component < components.Size(); ++component) {
            same = uniform[component] == components[component];
        }

        if (same) {
            found = true;
            return static_cast<bool>(tag.source.TryAppend(uniforms_[index].name.View()));
        }
    }

    // 모든 성분이 상수면 그 byte다(성분 순서 float → int32 → half — BytesValue의 거꾸로).
    const usize floats = layout->floatOffsets.Size();
    const usize ints = layout->int32Offsets.Size();
    if (components.Size() != floats + ints + layout->halfOffsets.Size()) {
        return true;
    }

    Array<uint32> bits(allocator_);
    for (const PlumeIrValue component : components) {
        uint32 constant = 0;
        if (!builder_.ConstantBits(component, constant)) {
            return true;
        }

        if (!bits.TryPushBack(constant)) {
            return false;
        }
    }

    if (!tag.value.TryResize(layout->valueBytes)) {
        return false;
    }

    for (usize index = 0; index < bits.Size(); ++index) {
        if (index < floats) {
            platform::MemoryCopy(tag.value.Data() + layout->floatOffsets[index], &bits[index],
                                 sizeof(uint32));
        } else if (index < floats + ints) {
            platform::MemoryCopy(tag.value.Data() + layout->int32Offsets[index - floats],
                                 &bits[index], sizeof(uint32));
        } else {
            // half 성분은 IR에서 float bit다(BytesValue — 저장 byte는 half).
            float wide = 0.0f;
            platform::MemoryCopy(&wide, &bits[index], sizeof(wide));
            const uint16 half = Float16::FromFloat(wide).bits;
            platform::MemoryCopy(tag.value.Data() + layout->halfOffsets[index - floats - ints],
                                 &half, sizeof(half));
        }
    }

    found = true;
    return true;
}

} // namespace rocks::plume_compiler_detail
