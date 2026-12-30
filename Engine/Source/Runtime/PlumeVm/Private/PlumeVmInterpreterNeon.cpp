// NEON 4폭 해석기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9절). Arm64에서만 만든다. kernel 매크로를
// 첫 include 앞에서 정하므로 unity 묶음에서 빠진다(UnityBuildPch 6.1절).
#define PLUME_VM_NAMESPACE plume_neon
#define PLUME_VM_KERNEL
#define PLUME_VM_ENTRY RunPlumeVmChunkNeon

#include <Base/Compiler.h>

#include "PlumeVmChunk.h"

#if ROCKS_ARCH_ARM64

#include "PlumeVmLaneNeon.h"

#include <Platform/Memory.h>

#include "PlumeVmKernelBody.h"

#endif
