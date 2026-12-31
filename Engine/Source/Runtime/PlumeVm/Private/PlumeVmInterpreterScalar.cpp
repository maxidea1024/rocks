// 폭 1 해석기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9절). kernel 매크로를 첫 include 앞에서
// 정하므로 unity 묶음에서 빠진다(UnityBuildPch 6.1절).
#define PLUME_VM_NAMESPACE plume_scalar
#define PLUME_VM_KERNEL
#define PLUME_VM_ENTRY RunPlumeVmChunkScalar

#include "PlumeVmChunk.h"
#include "PlumeVmLaneScalar.h"

#include <Platform/Memory.h>

#include "PlumeVmKernelBody.h"

namespace rocks::detail {

uint32 PlumeVmComputeScalar(PlumeVmOp op, uint32 a, uint32 b, uint32 c) noexcept {
    switch (op) {
    case PlumeVmOp::Rcp:
        return plume_scalar::Compute1<PlumeVmOp::Rcp>(a);
    case PlumeVmOp::Rsq:
        return plume_scalar::Compute1<PlumeVmOp::Rsq>(a);
    case PlumeVmOp::Sqrt:
        return plume_scalar::Compute1<PlumeVmOp::Sqrt>(a);
    case PlumeVmOp::Exp:
        return plume_scalar::Compute1<PlumeVmOp::Exp>(a);
    case PlumeVmOp::Exp2:
        return plume_scalar::Compute1<PlumeVmOp::Exp2>(a);
    case PlumeVmOp::Log:
        return plume_scalar::Compute1<PlumeVmOp::Log>(a);
    case PlumeVmOp::Log2:
        return plume_scalar::Compute1<PlumeVmOp::Log2>(a);
    case PlumeVmOp::Sin:
        return plume_scalar::Compute1<PlumeVmOp::Sin>(a);
    case PlumeVmOp::Cos:
        return plume_scalar::Compute1<PlumeVmOp::Cos>(a);
    case PlumeVmOp::Tan:
        return plume_scalar::Compute1<PlumeVmOp::Tan>(a);
    case PlumeVmOp::Asin:
        return plume_scalar::Compute1<PlumeVmOp::Asin>(a);
    case PlumeVmOp::Acos:
        return plume_scalar::Compute1<PlumeVmOp::Acos>(a);
    case PlumeVmOp::Atan:
        return plume_scalar::Compute1<PlumeVmOp::Atan>(a);
    case PlumeVmOp::Frac:
        return plume_scalar::Compute1<PlumeVmOp::Frac>(a);
    case PlumeVmOp::Noise:
        return plume_scalar::Compute1<PlumeVmOp::Noise>(a);
    case PlumeVmOp::Add:
        return plume_scalar::Compute2<PlumeVmOp::Add>(a, b);
    case PlumeVmOp::Sub:
        return plume_scalar::Compute2<PlumeVmOp::Sub>(a, b);
    case PlumeVmOp::Mul:
        return plume_scalar::Compute2<PlumeVmOp::Mul>(a, b);
    case PlumeVmOp::Div:
        return plume_scalar::Compute2<PlumeVmOp::Div>(a, b);
    case PlumeVmOp::Atan2:
        return plume_scalar::Compute2<PlumeVmOp::Atan2>(a, b);
    case PlumeVmOp::Fmod:
        return plume_scalar::Compute2<PlumeVmOp::Fmod>(a, b);
    case PlumeVmOp::Pow:
        return plume_scalar::Compute2<PlumeVmOp::Pow>(a, b);
    case PlumeVmOp::Noise2D:
        return plume_scalar::Compute2<PlumeVmOp::Noise2D>(a, b);
    case PlumeVmOp::Mad:
        return plume_scalar::Compute3<PlumeVmOp::Mad>(a, b, c);
    case PlumeVmOp::Lerp:
        return plume_scalar::Compute3<PlumeVmOp::Lerp>(a, b, c);
    case PlumeVmOp::Noise3D:
        return plume_scalar::Compute3<PlumeVmOp::Noise3D>(a, b, c);
    default:
        platform::Fatal("PlumeVm op has no scalar float kernel");
    }
}

} // namespace rocks::detail
