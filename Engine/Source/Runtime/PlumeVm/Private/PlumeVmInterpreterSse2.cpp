// SSE2 4폭 해석기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9절). x64에서만 만든다. kernel 매크로를 첫
// include 앞에서 정하므로 unity 묶음에서 빠진다(UnityBuildPch 6.1절).
#define PLUME_VM_NAMESPACE plume_sse2
#define PLUME_VM_KERNEL
#define PLUME_VM_ENTRY RunPlumeVmChunkSse2

#include <Base/Compiler.h>

#include "PlumeVmChunk.h"

#if ROCKS_ARCH_X64

#include "PlumeVmLaneSse2.h"

#include <Platform/Memory.h>

#include "PlumeVmKernelBody.h"

#endif
