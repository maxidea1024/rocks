#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// mesh를 context.profile로 쿠킹했을 때의 LOD마다의 화면 크기(StaticMeshRenderLod::screenSize)다.
// out은 쿠킹 LOD 순이고 통째로 바뀐다. LOD가 없는 빈 메시는 비어 있다.
//
// 화면 크기를 손으로 정했거나 줄이는 LOD가 없는 메시는 값만 읽는다. 줄이는 LOD가 있으면 줄인
// 오차에서 나오므로 LOD를 모두 빌드한다. 그래서 값이 꼭 필요할 때만 부른다.
//
// context는 allocator, registry, access, profile, dependencies를 채운다. scheduler와 scratch가
// 있으면 나눠 만든다. mesh 패키지는 dependencies로 연다.
//
// 사용 예:
//   Array<float> sizes(allocator);
//   if (auto built = BuildStaticMeshScreenSizes(context, mesh, sizes); !built) { return built; }
//
// 오류(진단은 context.failure, related = 원인 에셋): dependencies나 bulk 저장소가 없거나 열 수 없음
// MissingDependency, 정적 메시가 아님 TypeMismatch, 원본 LOD를 읽지 못하거나 쓸 LOD가 없음
// InvalidSource, 틀린 설정 InvalidSetting, 빌드 오류, 할당 실패. 실패하면 out은 그대로다.
//
// 스레드: context의 Registry를 소유한 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshScreenSizes(CookContext& context, AssetId mesh,
                                                            Array<float>& out) noexcept;

} // namespace rocks
