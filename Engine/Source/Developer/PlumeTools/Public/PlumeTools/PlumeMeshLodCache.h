#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <PlumeTools/PlumeMeshLodUnresolved.h>

namespace rocks {

// LOD 값 채우기 규칙 버전이다(10.17.2절). 채우는 규칙이 바뀌면 올린다 — 시스템·이미터 쿠킹 설정
// 키가 담아 규칙이 바뀌면 다시 쿠킹한다.
inline constexpr uint32 PlumeMeshLodCacheVersion = 1;

// Mesh 렌더러 원소마다 lodLevel·lodBias를 binding 값으로 채운다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.2절 — UE CacheFromCompiledData). 차례:
// 1. binding 기본값(PlumeReadBindingInt — 값 byte).
// 2. binding 이름이 있고 compiled가 있으면 PlumeResolveParameterBinding(binding, emitterName)으로
// 푼
//    이름을 PlumeFindCompiledStaticVariable로 찾아 타입이 int인 기록 값으로 덮는다.
// 3. 기록이 없거나 타입이 다르면 기본값 그대로이고, 그 binding이 원소의 지금 lodMode가 쓰는 것이면
//    (LodLevel → lodLevelBinding, LodBias → lodBiasBinding) unresolved 끝에 더한다(PUD234).
// compiled가 null이면(시스템 밖 이미터 쿠킹) 기본값만 쓰고 unresolved에 더하지 않는다. 로그는 쓰지
// 않는다 — 부르는 쪽이 unresolved를 쿠킹 진단·편집기 메시지로 알린다.
//
// 사용 예:
//   Array<PlumeMeshLodUnresolved> unresolved(allocator);
//   if (auto cached = PlumeCacheMeshLodValues(mesh, "Fire", &data, unresolved); !cached) {
//       return cached;
//   }
//
// 오류: 값 binding의 타입·길이가 틀리면 PlumeReadBindingInt의 오류(InvalidArgument·NotFound),
// binding 이름 첫 마디가 Particles.면 InvalidArgument, 할당 실패 OutOfMemory. 실패하면 그때까지
// 채운 원소 값과 unresolved는 남는다(쿠킹은 사본을 되돌리고, 편집기는 트랜잭션으로 되돌린다). 편집
// 데이터 없는 빌드(ROCKS_WITH_EDITOR_DATA 0)는 Unsupported다(binding이 편집 데이터). 수명:
// renderer는 부르는 동안 쓸 수 있어야 한다(소유 스레드 — meshes 원소의 비참조 필드를 쓴다).
ROCKS_PLUMETOOLS_API Result<void>
PlumeCacheMeshLodValues(PlumeMeshRendererProperties& renderer, StringView emitterName,
                        const PlumeCompiledSystemData* compiled,
                        Array<PlumeMeshLodUnresolved>& unresolved) noexcept;

} // namespace rocks
