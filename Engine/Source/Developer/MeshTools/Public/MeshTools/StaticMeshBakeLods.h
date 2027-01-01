#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
class Package;
class PackageBulkSource;
class StaticMesh;
class StaticMeshBakeInput;
struct CookContext;
struct StaticMeshLodAdjustment;

// 정적 메시의 굽기 LOD 자료를 빌드한다(Docs/Design/Ignis 14.8.4절 — 정적 조명 굽기 추출). out에
// 쿠킹 LOD마다 빌드 결과 하나를 쿠킹 LOD 순서로 담는다. 쿠킹과 같은 LOD 입력 선택(생성 LOD의 baked
// 원본, 원본 없는 LOD 빼기)·섹션 정보·빌드 설정을 쓰므로 LOD 번호·정점·라이트맵 UV가 쿠킹 결과와
// 같다. 빌드 설정이 useFullPrecisionUVs 거짓이면 쿠킹이 UV를 half로 저장하므로 모든 UV 채널을 같은
// 반올림(float → half → float)으로 낮춘다(굽기와 런타임이 같은 UV를 본다 — 14.7.4절 끝).
//
// 조립 메시(StaticMesh::assembly)는 바탕의 LOD만 준다. 라이트맵을 쓰지 않으므로 라이트맵 UV를
// 만들지 않는다. 부품까지 펼친 모양은 BuildStaticMeshBakeOccluder가 준다.
//
// 인자:
// - mesh: 에디터에서 연 정적 메시(원본 LOD가 있어야 한다).
// - package: mesh를 담은 패키지다. 원본 bulk를 이 패키지에서 읽는다.
// - names: mesh를 담은 Registry의 Name pool이다(슬롯 이름·속성 이름).
// - adjustment: 이 에디터의 대상 프로파일에서 찾은 mesh의 LOD 그룹
//   보정이다(FindStaticMeshLodAdjustment). 쿠킹처럼 적용한다.
// - out: 성공하면 통째로 바뀐다. 실패하면 그대로다.
// - failure: 실패하면 원본 읽기·빌드 진단을 채운다(없으면 null). failedLod: 실패한 쿠킹 LOD 번호다.
//
// 오류: 쿠킹 LOD가 없음 InvalidArgument(원본 LOD가 모두 비었다), 원본 읽기·빌드 실패는 그
// 오류(MeshSource::Load·BuildStaticMeshLod), 할당 실패 OutOfMemory.
//
// 예:
//   Array<StaticMeshBuildResult> lods(allocator);
//   if (auto built = BuildStaticMeshBakeLods(mesh, package, *registry.Names(), adjustment, lods);
//       !built) {
//       return built;
//   }
//
// 스레드: package·mesh를 읽기만 한다(그 Registry 소유 스레드에서 부른다 — MeshSource::Load).
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh,
                                                         const Package& package, NamePool& names,
                                                         const StaticMeshLodAdjustment& adjustment,
                                                         Array<StaticMeshBuildResult>& out,
                                                         MeshDiagnostic* failure = nullptr,
                                                         uint32* failedLod = nullptr) noexcept;

// 같은 빌드를 패키지 대신 bulk 원본에서 읽는다(쿠킹 처리기와 같은 원본 — 시험·도구). 규칙·오류는
// 위와 같고 원본 읽기 오류는 MeshSource::Load(PackageBulkSource) 것이다. 스레드: bulk 원본을 쓰는
// 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh,
                                                         PackageBulkSource& bulk, NamePool& names,
                                                         const StaticMeshLodAdjustment& adjustment,
                                                         Array<StaticMeshBuildResult>& out,
                                                         MeshDiagnostic* failure = nullptr,
                                                         uint32* failedLod = nullptr) noexcept;

// 미리 읽어 둔 입력으로 같은 빌드를 한다. 메시와 패키지를 만지지 않는다. 오류: 읽은 적이 없는 입력
// InvalidArgument, 나머지는 위와 같다. 스레드: bulk 원본을 쓰는 스레드면 어디서나 된다.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshBakeLods(const StaticMeshBakeInput& input,
                                                         PackageBulkSource& bulk, NamePool& names,
                                                         Array<StaticMeshBuildResult>& out,
                                                         MeshDiagnostic* failure = nullptr,
                                                         uint32* failedLod = nullptr) noexcept;

// 굽기에서 빛을 가리는 LOD 0이다. 조립 메시면 부품까지 펼친 메시이고(Docs/Design/Polyte 11.7절)
// 보통 메시면 BuildStaticMeshBakeLods의 LOD 0에서 라이트맵 UV를 뺀 것이다. 조립 메시는 붙임들이
// 같은 UV를 나눠 쓰므로 라이트맵을 받지 않는다.
//
// 인자:
// - context: allocator, registry, access, package, entry, profile을 채운다. dependencies는 부품
//   패키지를 여는 길이다. mesh가 context.package 안에 있지 않아도 그것으로 연다. scheduler와
//   scratch가 있으면 나눠 만든다.
// - mesh: StaticMesh다. 부르는 동안 빌리지 않는다.
// - out: 성공하면 통째로 바뀐다. 실패하면 그대로다.
//
// 오류(진단은 context.failure): mesh가 비었음 InvalidArgument, 조립 목록이 틀림 InvalidSetting, 열
// 수 없는 메시나 부품 MissingDependency, 원본 읽기와 빌드의 오류, 할당 실패.
//
// 예:
//   EditorDependencyOpener opener(packages, opens);
//   context.dependencies = &opener;
//   StaticMeshBuildResult occluder(allocator);
//   if (auto built = BuildStaticMeshBakeOccluder(context, mesh, occluder); !built) { return built;
//   }
//
// 스레드: context의 Registry 소유 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshBakeOccluder(CookContext& context,
                                                             ObjectHandle mesh,
                                                             StaticMeshBuildResult& out) noexcept;

} // namespace rocks
