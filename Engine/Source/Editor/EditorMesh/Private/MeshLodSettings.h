#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
class SkeletalMeshLodSettings;
struct ObjectAccessContext;

} // namespace rocks

namespace rocks::editor {

// 빌린 LOD 설정 에셋을 읽는 함수다. 돌려준 값을 ReadMeshLodSettings가 그대로 준다.
using MeshLodSettingsReader = Delegate<Result<bool>(const SkeletalMeshLodSettings&)>;

// LOD 설정 에셋 asset(SkeletalMesh::lodSettings의 객체)을 빌려 read를 부른다. 메시를 빌린 동안에도
// 부를 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto read = ReadMeshLodSettings(registry, access, mesh.lodSettings.Handle(),
//                                   MeshLodSettingsReader::CreateLambda(
//                                       [&](const SkeletalMeshLodSettings& settings) noexcept {
//                                           return SkeletalMeshLodPresetsDiffer(mesh, settings);
//                                       }));
//
// 오류: 빌리기의 오류(asset이 null이거나 닫힌 에셋), read의 오류.
Result<bool> ReadMeshLodSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, const MeshLodSettingsReader& read) noexcept;

} // namespace rocks::editor
