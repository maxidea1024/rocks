// 폭 1 해석기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9절). kernel 매크로를 첫 include 앞에서
// 정하므로 unity 묶음에서 빠진다(UnityBuildPch 6.1절).
#define PLUME_VM_NAMESPACE plume_scalar
#define PLUME_VM_KERNEL
#define PLUME_VM_ENTRY RunPlumeVmChunkScalar

#include "PlumeVmChunk.h"
#include "PlumeVmLaneScalar.h"

#include <Platform/Memory.h>

#include "PlumeVmKernelBody.h"
