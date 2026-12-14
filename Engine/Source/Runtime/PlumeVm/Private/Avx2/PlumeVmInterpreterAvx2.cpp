// AVX2 8폭 해석기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9절). x64에서만 만들고, 모든 kernel 함수에
// AVX2 함수 단위 target 속성을 건다(FMA 없음). 실행은 CPU가 AVX2를 지원할 때만 이 진입점을 고른다.
// kernel 매크로를 첫 include 앞에서 정하므로 unity 묶음에서 빠진다(UnityBuildPch 6.1절).
#define PLUME_VM_NAMESPACE plume_avx2
#define PLUME_VM_KERNEL ROCKS_TARGET_X64_AVX2
#define PLUME_VM_ENTRY RunPlumeVmChunkAvx2

#include <Base/Compiler.h>

#include "../PlumeVmChunk.h"

#if ROCKS_ARCH_X64

#include "PlumeVmLaneAvx2.h"

#include <Platform/Memory.h>

#include "../PlumeVmKernelBody.h"

#endif
