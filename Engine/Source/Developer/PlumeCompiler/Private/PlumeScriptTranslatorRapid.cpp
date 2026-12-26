#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Hash/Fnv1a.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeAssignmentDefault.generated.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 즉시 상수·Plume.Assignment·번역기 상수다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.7절, UE HandleParameterRead·GetRapidIterationParameter·
// UNiagaraNodeAssignment·GetUniqueCallerID).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView RapidCallIdName = "Translator.CallID";
// Translator.CallID 기준의 역할 간격이다(PUD63 — 역할 번호 × 1024).
constexpr uint32 RapidCallIdRoleStride = 1024;

} // namespace

bool PlumeScriptTranslator::IsRapidIterationType(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || type == PlumeTypes::Bool) {
        return false;
    }

    return layout->typeClass == PlumeTypeClass::Numeric ||
           layout->typeClass == PlumeTypeClass::Struct;
}

bool PlumeScriptTranslator::IsModuleInputName(Name name) const noexcept {
    NameLease lease;
    StringView rest;
    return TranslatorFirstSegmentIs(NameText(name, lease), TranslatorModuleNamespace, rest);
}

uint32 PlumeScriptTranslator::DepthOf(uint32 node) const noexcept {
    return frames_[nodes_[node].frame].depth;
}

bool PlumeScriptTranslator::RapidName(uint32 at, StringView aliased,
                                      StringBuilderBase& out) const noexcept {
    // 이미터 틀·입자 단계는 Constants.<이미터>.<이름>, 시스템 틀은 Constants.<이름>(UE SystemScript
    // 모드), 이미터 이름 없는 입자 단계는 이름 그대로다(06.12.11 PU4e1).
    const FrontFrame& frame = frames_[nodes_[at].frame];
    if (!frame.emitter.IsEmpty()) {
        return out.TryAppend(TranslatorConstantsNamespace) &&
               out.TryAppend(TranslatorNameSeparator) && out.TryAppend(frame.emitter) &&
               out.TryAppend(TranslatorNameSeparator) && out.TryAppend(aliased);
    }

    if (frame.context == PlumeScriptContext::System) {
        return out.TryAppend(TranslatorConstantsNamespace) &&
               out.TryAppend(TranslatorNameSeparator) && out.TryAppend(aliased);
    }

    return static_cast<bool>(out.TryAppend(aliased));
}

uint32 PlumeScriptTranslator::RapidConstant(StringView text, PlumeTypeId type,
                                            Span<const uint8> defaultBytes, Guid node,
                                            Name pin) noexcept {
    // 기본값 byte는 여기서 처음 검사한다(즉시 상수 길에선 기본값 상수를 만들지 않는다).
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout != nullptr && !defaultBytes.IsEmpty() && defaultBytes.Size() != layout->valueBytes) {
        ReportType(PlumeCompileMessageCode::InvalidPinValue, node, pin, type);
        return ErrorValue();
    }

    if (request_.rapidIteration) {
        return UniformValue(text, type, true, defaultBytes, node, pin);
    }

    // 굽기: 이름과 타입이 함께 같은 값(UE OverrideModuleConstants.Find), 없으면 기본값, 없으면 0
    // (UE "Likely added since this system was last compiled").
    for (const PlumeCompileConstant& constant : request_.rapidIterationValues) {
        if (constant.type == type && NameTextEquals(constant.name, text)) {
            return BytesValue(PlumePinTypeRef{type, false}, constant.value, node, pin);
        }
    }

    if (!defaultBytes.IsEmpty()) {
        return BytesValue(PlumePinTypeRef{type, false}, defaultBytes, node, pin);
    }

    return ZeroValue(PlumePinTypeRef{type, false}, node, pin);
}

uint32 PlumeScriptTranslator::ReadRapidParameter(uint32 at, Name name, PlumeTypeId type,
                                                 uint32 head, Span<const uint8> defaultBytes,
                                                 Guid node, Name pin) noexcept {
    uint32 written = FrontNone;
    if (ReadWritten(name, type, head, node, pin, written)) {
        return written;
    }

    NameLease lease;
    StringBuilder<> rapid(allocator_);
    if (!RapidName(at, NameText(name, lease), rapid)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    // 뒤의 같은 이름 읽기도 이 값이다(떨어진 값 기록 — PUD62).
    return RecordImplicit(name, RapidConstant(rapid.View(), type, defaultBytes, node, pin));
}

uint32 PlumeScriptTranslator::RapidInputValue(uint32 node, StringView text, PlumePinTypeRef type,
                                              Span<const uint8> defaultBytes, Guid id,
                                              Name pin) noexcept {
    // 호출 틀 안이면 늘 함수 매개변수다(UE GetFunctionParameter가 함수 문맥 안이면 참).
    if (CallerOf(node) != FrontNone) {
        Report(PlumeCompileMessageCode::RapidIterationFunctionParameter, id, pin, text);
        return ErrorValue();
    }

    // static은 즉시 상수 타입이고 값은 staticValues의 그 이름이다(static 값 전파).
    if (type.isStatic) {
        int32 fallback = 0;
        if (!defaultBytes.IsEmpty()) {
            StaticOf(BytesValue(type, defaultBytes, id, pin), fallback);
        }

        auto found = request_.registry.Names().TryFind(text);
        return MakeStatic(type.type, found ? FindStatic(found.Value(), fallback) : fallback);
    }

    if (!IsRapidIterationType(type.type)) {
        Report(PlumeCompileMessageCode::RapidIterationType, id, pin, text);
        return ErrorValue();
    }

    // 단계 틀 Input 이름 그대로다(별칭·Constants. 없음 — UE Input 변수 이름).
    return RapidConstant(text, type.type, defaultBytes, id, pin);
}

uint32 PlumeScriptTranslator::TranslatorConstantValue(uint32 node, StringView text,
                                                      PlumePinTypeRef type, Guid id,
                                                      Name pin) noexcept {
    if (EqualsIgnoringAsciiCase(text, TranslatorBeginDefaultsName)) {
        // 기본값 핀 사슬의 맵 뿌리다: 그 틀에서 기본값을 푸는 자리의 맵이다(06.12.17 PU4f2d1a —
        // UE GetParameterInternal 5547, 자리 밖은 InitializingDefaults 오류).
        if (defaultSites_.IsEmpty() || defaultSites_.Last().frame != nodes_[node].frame) {
            Report(PlumeCompileMessageCode::BeginDefaultsOutsideDefault, id, pin, text);
            return ErrorValue();
        }

        if (type.isStatic || type.type != PlumeTypes::ParameterMap) {
            Report(PlumeCompileMessageCode::ConstantTypeMismatch, id, pin, text);
            return ErrorValue();
        }

        return MakeMap(defaultSites_.Last().head);
    }

    if (!EqualsIgnoringAsciiCase(text, RapidCallIdName)) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, pin, text);
        return ErrorValue();
    }

    if (type.isStatic || type.type != PlumeTypes::Int) {
        Report(PlumeCompileMessageCode::ConstantTypeMismatch, id, pin, text);
        return ErrorValue();
    }

    // 기준 = FNV-1a 32(이미터 이름) + 역할 번호 × 1024, 읽을 때마다 +1(uint32 감김 — PUD63).
    const uint32 base =
        Fnv1a32(request_.emitterName) + static_cast<uint32>(request_.role) * RapidCallIdRoleStride;
    const PlumeIrValue constant = ConstantOf(PlumeIrType::Int, base + callIds_);
    ++callIds_;
    return MakeValue(PlumeTypes::Int, Span<const PlumeIrValue>(&constant, 1));
}

uint32 PlumeScriptTranslator::AssignmentDefault(Span<const uint8> value, StringView binding,
                                                PlumePinTypeRef type, uint32 head, Guid id,
                                                Name pin) noexcept {
    if (!binding.IsEmpty()) {
        // 엔진 상수 기본값은 들어온 맵에서 읽는다(UE 기본값 핀에 그 엔진 상수를 잇는다).
        auto bindingName = request_.registry.Names().TryIntern(binding);
        if (!bindingName) {
            outOfMemory_ = outOfMemory_ || bindingName.Error() == ErrorCode::OutOfMemory;
            Report(PlumeCompileMessageCode::InternalError, id, pin, binding);
            return ErrorValue();
        }

        return ReadParameter(bindingName.Value(), type.type, head, FrontNone, id, pin);
    }

    return value.IsEmpty() ? FrontNone : BytesValue(type, value, id, pin);
}

bool PlumeScriptTranslator::LowerAssignment(uint32 node) noexcept {
    const Guid id = GraphNodeOf(node).id;
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, GraphNodeOf(node).properties.bytes.View(),
                                            GeneratedType<PlumeAssignmentNodeProperties>::Schema());
    auto callName =
        reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
    auto defaults = reader ? reader.Value().OpenStructArray(
                                 "defaults", GeneratedType<PlumeAssignmentDefault>::Schema())
                           : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    if (!callName || !defaults) {
        outOfMemory_ = outOfMemory_ || (!defaults && defaults.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    // 이름 검사는 모듈 호출과 같다(호출 낮추기 2 — 한 번만).
    if (!nodes_[node].nameChecked) {
        if (!CheckCallName(node, callName.Value())) {
            return FailOutputs(node);
        }

        nodes_[node].nameChecked = true;
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 대상은 Source 밖 입력 핀(핀 순서 — targets 순서)이고 defaults[i]가 그 기본값이다.
    Array<Name> targets(allocator_);
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key != sourcePin_ &&
            !targets.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }
    }

    // 포트 타입 대상은 기본값 Record가 객체를 담지 못해 막는다(9.8.2절).
    for (const Name target : targets) {
        const PlumeTypeId targetType = PlumePinTypeOf(FindPin(node, target)->type).type;
        if (IsPortType(targetType)) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, id, target, targetType);
            return FailOutputs(node);
        }
    }

    Array<Span<const uint8>> values(allocator_);
    Array<StringView> bindings(allocator_);
    bool valid = defaults.Value().Count() == targets.Size();
    for (usize index = 0; valid && index < targets.Size(); ++index) {
        // 대상은 맵 변수다. Module. 대상은 쓰기 별칭이 Assignment 자신의 입력 이름이 되어
        // 막는다(UE 대상 고르기 목록에 Module. 이름이 없다).
        if (IsModuleInputName(targets[index])) {
            valid = false;
            break;
        }

        auto element = defaults.Value().Element(index);
        auto value = element ? element.Value().ReadBytes("value")
                             : Result<Span<const uint8>>::Failure(element.Error());
        auto binding = element ? element.Value().ReadText("binding")
                               : Result<StringView>::Failure(element.Error());
        if (!value || !binding || !values.TryPushBack(value.Value()) ||
            !bindings.TryPushBack(binding.Value())) {
            outOfMemory_ = outOfMemory_ || (!value && value.Error() == ErrorCode::OutOfMemory);
            valid = false;
            break;
        }

        // binding은 값과 함께 둘 수 없고 대상과 같은 타입의 엔진 상수여야 한다(PUD64).
        if (binding.Value().IsEmpty()) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(FindPin(node, targets[index])->type);
        const PlumeEngineConstant* constant = FindPlumeEngineConstant(binding.Value());
        auto constantType = constant != nullptr ? PlumeEngineConstantType(*constant)
                                                : Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
        valid = value.Value().IsEmpty() && constantType && !type.isStatic &&
                constantType.Value() == type.type;
    }

    if (!valid) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), callName.Value());
        return FailOutputs(node);
    }

    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (values_[map].IsError()) {
        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    // 별칭·깊이는 모듈 호출처럼 하나 늘린다(틀은 열지 않는다).
    NameLease frameLease;
    const StringView frameAlias = FrameAlias(node, frameLease);
    StringBuilder<> alias(allocator_);
    if ((!frameAlias.IsEmpty() &&
         (!alias.TryAppend(frameAlias) || !alias.TryAppend(TranslatorNameSeparator))) ||
        !alias.TryAppend(callName.Value()) || !NoteCalled(alias.View())) {
        outOfMemory_ = true;
        return FailOutputs(node);
    }

    // static 직접 설정 검사는 하지 않는다(대상 override는 Assignment 입력 핀 값을 바꾸는
    // 정상 경로다).
    const bool topLevel = DepthOf(node) + 1 <= 1;
    uint32 head = values_[map].map;
    for (usize index = 0; index < targets.Size(); ++index) {
        const Name target = targets[index];
        const PlumePinTypeRef type = PlumePinTypeOf(FindPin(node, target)->type);
        uint32 value = FrontNone;
        if (ResolveSource(node, target).kind != FrontSource::Kind::Default) {
            // 대상 핀 연결은 override 연결과 같은 결과의 지름길이다(PUD64).
            value = InputValue(node, target, type);
        } else {
            // 모듈 입력 Module.<대상>의 별칭 이름 "<별칭>.<대상>"이다. 대상 첫 마디의
            // StackContext·Emitter도 바꾼다(UE AliasAssignmentInputNamespace).
            NameLease targetLease;
            const StringView targetText = NameText(target, targetLease);
            StringBuilder<> read(allocator_);
            const bool appended = read.TryAppend(alias.View()) &&
                                  read.TryAppend(TranslatorNameSeparator) &&
                                  AppendAssignmentTarget(node, targetText, read);

            if (!appended) {
                outOfMemory_ = true;
                return FailOutputs(node);
            }

            auto readName = request_.registry.Names().TryIntern(read.View());
            if (!readName) {
                outOfMemory_ = outOfMemory_ || readName.Error() == ErrorCode::OutOfMemory;
                Report(PlumeCompileMessageCode::InternalError, id, target, read.View());
                return FailOutputs(node);
            }

            // 맵 히스토리 걷기의 읽기 이름 등록이다(모으기 번역 — 06.12.17 PU4f2d1b).
            if (!NoteAssignmentTouch(node, readName.Value(), readName.Value(), type, false)) {
                return FailOutputs(node);
            }

            // 엔진 상수 binding은 기본값 핀이 연결된 셈이라 즉시 상수가 아니다.
            const bool candidate = topLevel && bindings[index].IsEmpty();
            uint32 written = FrontNone;
            if (!type.isStatic &&
                ReadWritten(readName.Value(), type.type, head, id, target, written)) {
                value = written;
            } else if (!type.isStatic && candidate && IsRapidIterationType(type.type)) {
                // 즉시 상수 길은 기본값 byte를 그대로 넘긴다(기본값 상수를 미리 만들지 않음).
                value = ReadRapidParameter(node, readName.Value(), type.type, head, values[index],
                                           id, target);
            } else {
                const uint32 defaultValue =
                    AssignmentDefault(values[index], bindings[index], type, head, id, target);
                if (type.isStatic) {
                    StringBuilder<> rapid(allocator_);
                    if (candidate && !RapidName(node, read.View(), rapid)) {
                        outOfMemory_ = true;
                        return FailOutputs(node);
                    }

                    value = ReadStaticParameter(node, readName.Value(), type.type, head,
                                                defaultValue, rapid.View(), id, target);
                } else {
                    value =
                        ReadParameter(readName.Value(), type.type, head, defaultValue, id, target);
                }
            }
        }

        // 대상 이름에 쓰기 규칙으로 쓴다(별칭 규칙 적용 — StackContext·Module).
        const Name written = AliasName(node, target, id, target);
        if (!written.IsNone()) {
            head = WriteParameter(node, head, written, target, value, id, target, type.isStatic);
        }
    }

    // 히스토리 걷기의 대상 쓰기는 읽기 뒤다(모으기 번역 — UE Assignment 그래프는 MapGet 다음
    // MapSet).
    for (usize index = 0; collect_ && index < targets.Size(); ++index) {
        const Name target = targets[index];
        const Name written = AliasName(node, target, id, target);
        if (!written.IsNone() &&
            !NoteAssignmentTouch(node, written, target, PlumePinTypeOf(FindPin(node, target)->type),
                                 true)) {
            return FailOutputs(node);
        }
    }

    AddOutput(node, destPin_, MakeMap(head));
    return true;
}

} // namespace rocks::plume_compiler_detail
