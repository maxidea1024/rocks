#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {
class AssetDatabaseLock;
struct AssetDiagnostic;
class EditorPackageSet;
class NamePool;
class SkeletalMesh;
class Skeleton;
} // namespace rocks

namespace rocks::clip_retarget {

struct OpenedRetarget;

// 대상 메시에 맞춘 이동이 틀 때 다시 바뀌지 않도록 새 클립이 가리킬 뼈대의
// pose다(Docs/Design/PoseRetarget 6.3절 "대상 메시의 비율").
struct RetargetSourcePose {
    explicit RetargetSourcePose(Allocator& allocator) noexcept : pose(allocator) {
    }

    // 비어 있으면 가리킬 pose가 필요 없다.
    Name name;
    // 뼈대에 없는 pose다. pose를 뼈대에 더해야 한다.
    bool isNew = false;
    Array<Transform> pose;
};

// mesh로 만든 클립이 가리킬 pose를 찾는다. 없으면 meshName으로 새 이름을 짓는다. 오류: 이름을
// pool에 넣는 오류, OutOfMemory. 실패하면 out은 정하지 않는다.
Result<void> FindRetargetSourcePose(const Skeleton& skeleton, const SkeletalMesh& mesh,
                                    StringView meshName, NamePool& names,
                                    RetargetSourcePose& out) noexcept;

// 열어 둔 대상 메시와 뼈대로 부른다. meshId의 이름을 meshName으로 쓴다.
Result<void> FindRetargetSourcePose(EditorPackageSet& set, const OpenedRetarget& assets,
                                    AssetId meshId, RetargetSourcePose& out) noexcept;

// 대상 뼈대에 pose를 더하고 저장할 수 있는지 본다. 오류(Error 로그, failure 진단): 저장하지 않은
// 편집이 있음 Busy, EditorPackageSet::CheckWritable의 것.
Result<void> CheckSkeletonWritable(EditorPackageSet& set, AssetId skeleton,
                                   AssetDiagnostic* failure) noexcept;

// added를 대상 뼈대에 더하고 저장한다. 실패하면 뼈대는 앞의 상태다. 오류(Error 로그, failure 진단):
// CheckSkeletonWritable의 것, ValidateSkeleton과 저장의 것, OutOfMemory.
Result<void> SaveRetargetSourcePose(EditorPackageSet& set, const AssetDatabaseLock& lock,
                                    const OpenedRetarget& assets, const RetargetSourcePose& added,
                                    AssetDiagnostic* failure) noexcept;

} // namespace rocks::clip_retarget
