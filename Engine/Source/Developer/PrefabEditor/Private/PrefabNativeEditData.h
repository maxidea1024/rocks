#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

// prefab으로 저장할 객체가 리플렉션 밖 편집 데이터(native 편집 데이터)를 가졌는지 본다(Docs/Design/
// LevelPackage/07-ComponentData.ko.md 7.3절). 지형의 높이나 칠한 식생이 그런 데이터다.
namespace rocks {

// objects 가운데 저장할 native 편집 데이터가 있는 것이 있으면 저장을 거부한다. prefab 패키지는 이
// 데이터를 담지 않으므로 그대로 저장하면 조용히 사라진다. hook이 아무 byte도 쓰지 않는 객체(빈
// 데이터)는 잃을 것이 없어 받는다.
//
// objects는 world의 살아 있는 객체다(Actor와 그 아래 객체를 부르는 쪽이 모은다). asset은 저장할
// prefab이고 로그와 진단에 쓴다. 게임 스레드에서 부른다.
//
// 사용 예:
//   if (auto checked = RefusePrefabNativeEditData(world, objects.View(), asset, failure); !checked)
//   {
//       return Result<Out>::Failure(checked.Error());
//   }
//
// 오류: 데이터가 있는 객체가 있음 Unsupported·PrefabUnsaveableNode와 객체마다 Error 로그, hook의
// 오류, 타입 조회의 오류, 할당 실패.
Result<void> RefusePrefabNativeEditData(World& world, Span<const ObjectHandle> objects,
                                        AssetId asset, AssetDiagnostic* failure) noexcept;

// actors와 그 아래 객체를 모두 모아 RefusePrefabNativeEditData로 본다. 오류는 같다.
Result<void> RefusePrefabActorsNativeEditData(World& world, Span<const ObjectHandle> actors,
                                              AssetId asset, AssetDiagnostic* failure) noexcept;

// prefab 인스턴스 하나의 객체를 RefusePrefabNativeEditData로 본다. numbers는 수집이 채운 주소 번호
// 대응이다(PrefabCollectInput::numbers — 열쇠가 인스턴스의 살아 있는 객체다). 오류는 같다.
Result<void> RefusePrefabInstanceNativeEditData(World& world,
                                                const HashMap<ObjectHandle, uint32>& numbers,
                                                AssetId asset, AssetDiagnostic* failure) noexcept;

} // namespace rocks
