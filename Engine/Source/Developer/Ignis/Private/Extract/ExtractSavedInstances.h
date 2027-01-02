#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// 저장한 자료로 만드는 인스턴스(식생)를 굽기에 넣는 일이다(Docs/Design/Ignis 14.8.11절). 순회가
// 컴포넌트마다 묶음의 목록을 적고, 하늘을 고른 뒤에 쓸 묶음의 인스턴스만 읽는다.
namespace rocks {

class SavedInstanceSource;
class World;

} // namespace rocks

namespace rocks::bake_extract {

struct ExtractGame;
struct ExtractState;
struct MeshPlacement;

// component의 인스턴스를 내는 소스다. 없으면 null이다. 창구의 일에서만 부른다. 오류: 컴포넌트의
// 타입을 읽지 못함.
Result<const SavedInstanceSource*> FindSavedInstanceSource(const ExtractState& state, World& world,
                                                           ObjectHandle component) noexcept;

// placement의 컴포넌트가 보이면 그 묶음을 state.savedGroups에 더하고, 읽은 에셋을 적는다. 굽기에도
// 하늘에도 쓸 수 없는 묶음은 뺀다. 창구의 일에서만 부른다. 오류: 소스의 오류, 컴포넌트가
// SceneComponent가 아니면 InvalidArgument, 할당 실패.
Result<void> ListSavedGroups(ExtractState& state, ExtractGame& game,
                             const SavedInstanceSource& source,
                             const MeshPlacement& placement) noexcept;

// 쓸 묶음의 인스턴스를 읽어 메시 컴포넌트로 넣고 state.savedGroups를 비운다. 빛을 가리는 묶음은
// state.meshComponents로, 하늘에만 보이는 묶음은 state.skyMeshes로 간다. SelectSky 뒤,
// CollectSkyCapture 앞에 부른다. 오류: 적은 뒤에 자료가 바뀌었거나 컴포넌트가 사라졌으면
// NotReady(처음부터 다시 추출한다), 소스가 낸 수나 번호의 순서가 틀리면 CorruptData, 취소, 할당
// 실패.
Result<void> ReadSavedGroups(ExtractState& state) noexcept;

} // namespace rocks::bake_extract
