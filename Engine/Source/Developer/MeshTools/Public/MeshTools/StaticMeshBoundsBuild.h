#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>

// 에디터 정적 메시의 상자를 쿠킹하지 않고 구한다. 에디터 메시 패키지에는 렌더 데이터가 없으므로
// 정적 메시 쿠킹 처리기와 같은 입력 선택(LOD 그룹, 플랫폼 값)과 빌드로 LOD 0을 만든다. 쿠킹한 메시
// 없이 레벨을 만들고 저장하는 도구가 쓴다(Docs/Design/Terrain 8.13.6절).
//
// 사용 예:
//   uint64 opens = 0;
//   EditorDependencyOpener dependencies(packages, opens);
//   CookContext context;
//   context.allocator = &allocator;
//   context.registry = &packages.Registry();
//   context.access = packages.Access();
//   context.profile = &profile;
//   context.dependencies = &dependencies;
//   auto bounds = BuildStaticMeshBounds(context, mesh);
namespace rocks {

// mesh를 context.profile로 쿠킹했을 때의 renderData.box와 sphereRadius다(에셋의 bounds 확장은 들지
// 않는다). 높이 그림으로 미는 메시면 민 모양까지, 조립 메시면 부품까지 담는다. LOD도 부품도 없는 빈
// 메시는 0이다.
//
// context는 allocator, registry, access, profile, dependencies를 채운다. scheduler와 scratch가
// 있으면 나눠 만든다. mesh 패키지는 dependencies로 연다. 부르는 쪽은 다른 Registry의 접근 범위 안에
// 있어도 된다(안에서 context.access 범위를 연다).
//
// 오류(진단은 context.failure, related = 원인 에셋): dependencies나 bulk 저장소가 없거나 열 수 없음
// MissingDependency, 정적 메시가 아님 TypeMismatch, 소스 LOD를 읽지 못함 InvalidSource, 틀린 설정
// InvalidSetting, 빌드 오류, 할당 실패.
//
// 스레드: context의 Registry를 소유한 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<MeshBuildBounds> BuildStaticMeshBounds(CookContext& context,
                                                                  AssetId mesh) noexcept;

} // namespace rocks
