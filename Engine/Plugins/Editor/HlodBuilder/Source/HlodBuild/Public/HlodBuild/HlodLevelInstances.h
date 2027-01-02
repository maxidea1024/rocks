#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <HlodBuild/HlodLevelScope.h>
#include <HlodBuildInterface/HlodSourceContext.h>

namespace rocks {

// level(편집 World의 주 Level)의 셀에 합쳐지는 레벨 인스턴스(Embedded)를 같은 World에 모두
// 연다(Docs/ Design/Hlod 3.2절 4). 편집 World는 이것을 스스로 열지 않는다. 중첩된 것도 연다. out은
// 주 Level부터 바깥이 먼저인 차례다. 연 Level은 World가 가진다. 그래서 굽기만 하고 버릴 World에서
// 부른다.
//
// 예:
//   Array<HlodLevelScope> scopes(allocator);
//   if (auto opened = OpenHlodLevelInstances(context, world.MainLevel(), levelAsset, scopes);
//   !opened) {
//       return opened;
//   }
//   // 안쪽 레벨의 저장 전 처리(지형의 남은 병합)를 한 뒤 CollectHlodSources를 부른다.
//
// 오류(까닭은 Error 로그): 안쪽 레벨을 열 수 없거나 빠짐없이 열리지 않음 DependencyFailed, 레벨이
// 자기를 품음 InvalidArgument, 할당 실패. 실패하면 out은 쓸 수 없고 이미 연 Level은 World에 남는다.
ROCKS_HLODBUILD_API Result<void> OpenHlodLevelInstances(const HlodSourceContext& context,
                                                        ObjectHandle level, AssetId asset,
                                                        Array<HlodLevelScope>& out) noexcept;

} // namespace rocks
