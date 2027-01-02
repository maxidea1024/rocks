#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationComposition;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AssetSources;

// 파생 컴포지션이 부모에 대해 아는 것이다(Docs/Design/AnimationComposition 14.5절). 합친 내용에는
// 부모가 쓰던 클립이 남지 않으므로 따로 읽는다. 합친 세그먼트의 자리는 부모의 것과 같다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   (void)link.Read(packages, handle, composition, sources);
//   if (link.IsChild()) { const AssetId source = link.ParentClip(track, segment); ... }
class AnimationCompositionParentLink final {
public:
    // 자식에 적힌 바꾸기 하나다.
    struct Substitution {
        AssetId source{};
        // 풀리지 않으면 null이다.
        AssetId target{};
    };

    explicit AnimationCompositionParentLink(Allocator& allocator) noexcept
        : allocator_(allocator), substitutions_(allocator), unused_(allocator), clips_(allocator),
          firsts_(allocator) {
    }

    void Clear() noexcept;
    // handle의 내용 composition에서 읽는다. 부모, 부모의 클립, 바꿀 클립을 sources에 더한다. 부모가
    // 없는 컴포지션이면 비운다. 풀리지 않는 부모는 실패가 아니다. 오류: 할당 실패.
    Result<void> Read(EditorPackageSet& packages, ObjectHandle handle,
                      const AnimationComposition& composition, AssetSources& sources) noexcept;

    // 부모가 적혀 있는지다. 부모의 파일이 없어 참조가 끊겼어도 참이다.
    bool IsChild() const noexcept {
        return isChild_;
    }

    // 참조가 끊겼으면 null이다.
    ObjectHandle Parent() const noexcept {
        return parent_;
    }

    // 끊긴 참조면 찾던 에셋이다.
    AssetId ParentAsset() const noexcept {
        return asset_;
    }

    // 저장된 순서다. 검증의 Substitution 문제가 이 자리를 가리킨다.
    Span<const Substitution> Substitutions() const noexcept {
        return substitutions_.View();
    }

    // source의 바꾸기가 있는지다. 쓸 수 없는 것도 센다.
    bool HasSubstitution(AssetId source) const noexcept;

    // 부모가 쓰지 않는 바꾸기의 source다. 부모를 읽지 못했으면 비어 있다.
    Span<const AssetId> UnusedSources() const noexcept {
        return unused_.View();
    }

    // 부모의 그 세그먼트가 쓰는 클립이다. 없는 자리이거나 클립이 없으면 null이다.
    AssetId ParentClip(uint32 track, uint32 segment) const noexcept;

private:
    // 부모의 참조가 끊겼으면 찾던 에셋을 적는다.
    Result<void> FindMissingParent(EditorPackageSet& packages, ObjectHandle handle) noexcept;
    Result<void> ReadSubstitutions(EditorPackageSet& packages,
                                   const AnimationComposition& composition,
                                   AssetSources& sources) noexcept;
    Result<void> ReadParent(EditorPackageSet& packages, const AnimationComposition& parent,
                            AssetSources& sources) noexcept;

    Allocator& allocator_;
    bool isChild_ = false;
    ObjectHandle parent_{};
    AssetId asset_{};
    Array<Substitution> substitutions_;
    Array<AssetId> unused_;
    // 부모의 세그먼트마다의 클립이다. 줄의 순서로 잇는다.
    Array<AssetId> clips_;
    // 줄마다 clips_에서 시작하는 자리다. 끝에 전체의 수가 하나 더 있다.
    Array<uint32> firsts_;
};

} // namespace rocks::editor
