#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Plume/PlumePortRuntime.h>

#include "PlumeMeshRendererInfoBounds.h"

namespace rocks {

// mesh 렌더러 정보 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2·9.14.3절). 인스턴스 데이터는 없다. 함수 셋(판 1,
// specifier 없음)을 결합한다. VM 함수는 worker가 동시에 부른다(읽기만).
class PlumeMeshRendererInfoRuntime final : public PlumePortRuntime {
public:
    PlumeMeshRendererInfoRuntime(Array<PlumeMeshRendererInfoBounds>&& bounds, bool subImageBlend,
                                 const float (&subImageSize)[2]) noexcept;

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    // GPU 포트 word 다섯(Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md 8.29.2절):
    // subImageBlend, SubImageSize x·y, 메시 수, 경계 첫 값의 data 번호. 메시마다 min xyz·max xyz
    // float bit를 data 끝에 더한다. 오류: InvalidArgument(words 길이가 5가 아님·data 번호나 끝이
    // uint32 밖 — Error 로그), OutOfMemory.
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;

    // 메시 원소 차례의 경계다(렌더러 meshes와 같은 수).
    const Array<PlumeMeshRendererInfoBounds>& Bounds() const noexcept {
        return bounds_;
    }

    bool SubImageBlend() const noexcept {
        return subImageBlend_;
    }

    const float* SubImageSize() const noexcept {
        return subImageSize_;
    }

private:
    Array<PlumeMeshRendererInfoBounds> bounds_;
    bool subImageBlend_ = false;
    float subImageSize_[2] = {};
};

} // namespace rocks
