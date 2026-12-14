#pragma once

#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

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
    }
};

} // namespace rocks
