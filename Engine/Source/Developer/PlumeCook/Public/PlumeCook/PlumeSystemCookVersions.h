#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Base/Types.h>

// 시스템 쿠킹 설정 키의 버전 묶음이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2). 컴파일 키와 같은 넷, cutout 굽기 버전
// (10.13.4절 — 시스템 패키지 안 이미터 사본의 cutout), Mesh LOD 값 채우기 버전(10.17.2절)이다 —
// 패키지가 그대로여도 컴파일러·결과 형식·VM·굽기·LOD 채우기가 바뀌면 쿠킹을 다시 한다.
//
// 사용 예(시험 — 값 하나를 바꾼 키와 비교):
//   PlumeSystemCookVersions versions = CurrentPlumeSystemCookVersions();
//   ++versions.compiler;
//   WritePlumeSystemCookSettings(writer, versions);
namespace rocks {

struct PlumeSystemCookVersions {
    // PlumeCompilerVersion이다.
    uint32 compiler = 0;
    // PlumeCompiledFormatVersion이다.
    uint32 compiledFormat = 0;
    // PlumeVmFormatVersion이다.
    uint32 vmFormat = 0;
    // PlumeVmOpTableVersion이다.
    uint32 vmOpTable = 0;
    // PlumeCutoutBakeVersion이다.
    uint32 cutoutBake = 0;
    // PlumeMeshLodCacheVersion이다.
    uint32 meshLodCache = 0;
};

// 지금 빌드의 버전 묶음이다.
ROCKS_PLUMECOOK_API PlumeSystemCookVersions CurrentPlumeSystemCookVersions() noexcept;

// 버전 묶음을 설정 키로 쓴다(순서: compiler, compiledFormat, vmFormat, vmOpTable, cutoutBake,
// meshLodCache — u32 여섯). 실패는 writer 상태로 남는다.
ROCKS_PLUMECOOK_API void
WritePlumeSystemCookSettings(NuggetKeyWriter& writer,
                             const PlumeSystemCookVersions& versions) noexcept;

} // namespace rocks
