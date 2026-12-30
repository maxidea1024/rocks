#pragma once

#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

// 외부 함수 피연산자(입력·출력 각각) 수 상한이다(선언 inputCount·outputCount가 uint8).
inline constexpr uint32 PlumeVmMaxExternalOperands = 255;

// 실행이 외부 함수 맥락을 채운다(PlumeVmExternalContext의 friend). 공개 API가 아니다.
class PlumeVmExternalContextAccess {
public:
    struct Fields {
        const uint32* const* inputs = nullptr;
        const uint32* inputSteps = nullptr;
        uint32* const* outputs = nullptr;
        void* userData = nullptr;
        int32 rowCount = 0;
        int32 startRow = 0;
        uint32 inputCount = 0;
        uint32 outputCount = 0;
        uint32 seed = 0;
        uint32 site = 0;
        int32* randomCounters = nullptr;
    };

    static void Fill(PlumeVmExternalContext& context, const Fields& fields) noexcept {
        context.inputs_ = fields.inputs;
        context.inputSteps_ = fields.inputSteps;
        context.outputs_ = fields.outputs;
        context.userData_ = fields.userData;
        context.rowCount_ = fields.rowCount;
        context.startRow_ = fields.startRow;
        context.inputCount_ = fields.inputCount;
        context.outputCount_ = fields.outputCount;
        context.seed_ = fields.seed;
        context.site_ = fields.site;
        context.randomCounters_ = fields.randomCounters;
    }

    static Fields Read(const PlumeVmExternalContext& context) noexcept {
        Fields fields;
        fields.inputs = context.inputs_;
        fields.inputSteps = context.inputSteps_;
        fields.outputs = context.outputs_;
        fields.userData = context.userData_;
        fields.rowCount = context.rowCount_;
        fields.startRow = context.startRow_;
        fields.inputCount = context.inputCount_;
        fields.outputCount = context.outputCount_;
        fields.seed = context.seed_;
        fields.site = context.site_;
        fields.randomCounters = context.randomCounters_;
        return fields;
    }
};

} // namespace rocks
