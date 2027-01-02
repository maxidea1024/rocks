#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
struct AssetDiagnostic;
} // namespace rocks

namespace rocks::clip_retarget {

// 파생 컴포지션을 부모와 합친 독립 컴포지션이다(Docs/Design/AnimationComposition 14.6절). 복제가
// 열린 패키지를 읽으므로 저장하지 않는 새 패키지로 두고, 범위가 끝날 때 닫는다. 원본은 그대로다.
//
//   MergedCompositionCopy merged(set);
//   if (auto made = merged.Make(child, failure); !made) { return made; }
//   auto stored = set.Duplicate(merged.Id(), ...);
class MergedCompositionCopy {
public:
    explicit MergedCompositionCopy(EditorPackageSet& set) noexcept;
    ~MergedCompositionCopy();
    MergedCompositionCopy(const MergedCompositionCopy&) = delete;
    MergedCompositionCopy& operator=(const MergedCompositionCopy&) = delete;

    // 열린 child를 합친다. 한 번만 부른다. 오류(failure 진단): EditorPackageSet::Create의 것,
    // MergeChildAnimationComposition의 것, 쓸 수 없는 바꾸기가 있으면 DependencyFailed.
    Result<void> Make(ObjectHandle child, AssetDiagnostic* failure) noexcept;

    // 만든 패키지다. Make가 성공하기 전에는 null이다.
    AssetId Id() const noexcept {
        return id_;
    }

private:
    Result<void> Fill(ObjectHandle child, ObjectHandle made) noexcept;

    EditorPackageSet* set_;
    AssetId id_;
};

} // namespace rocks::clip_retarget
