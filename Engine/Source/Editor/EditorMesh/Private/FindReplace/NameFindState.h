#pragma once

#include "NameFindResult.h"
#include "NameFindSettings.h"
#include "NameFinder.h"
#include "NameTextTable.h"

#include <AnimationTools/AnimationNameEditing.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 한 번에 보이는 제안의 수다. 더 있으면 글을 더 쳐서 좁힌다.
inline constexpr usize MaxNameSuggestions = 100;

// Find/Replace 탭의 상태다(Docs/Design/MeshEditor 17.12절 MX9h2): 찾는 종류, 종류마다의 조건,
// 결과. 조건이나 에셋이 바뀌면 IsStale이 참이 되고, 화면이 프레임에 한 번 Update로 다시 찾는다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   NameFindState state(allocator, packages);
//   ROCKS_RETURN_IF_ERROR(state.SetFind("Smile"));
//   if (state.IsStale()) { ROCKS_RETURN_IF_ERROR(state.Update()); }
//   Show(state.Results());
class NameFindState final {
public:
    // packages는 이 객체보다 오래 산다.
    NameFindState(Allocator& allocator, EditorPackageSet& packages) noexcept;

    NameFindState(const NameFindState&) = delete;
    NameFindState& operator=(const NameFindState&) = delete;

    // 에셋을 그만 읽는다. 결과가 비고, 그 뒤로는 낡지 않는다. packages가 사라지기 전에 부른다.
    void Release() noexcept;

    // 결과의 이름을 읽을 테이블이다.
    const NameTextTable& Texts() const noexcept {
        return finder_.Texts();
    }

    AnimationNameKind Kind() const noexcept {
        return kind_;
    }

    // 지금 종류의 조건이다.
    const NameFindSettings& Settings() const noexcept {
        return settings_[static_cast<usize>(kind_)];
    }

    void SetKind(AnimationNameKind kind) noexcept;
    // 오류: 할당 실패(그대로다).
    Result<void> SetFind(StringView text) noexcept;
    Result<void> SetReplace(StringView text) noexcept;
    void SetMatchCase(bool on) noexcept;
    void SetWholeWord(bool on) noexcept;
    void SetMorphTargets(bool on) noexcept;
    void SetMaterials(bool on) noexcept;
    void SetSkeleton(AssetId skeleton) noexcept;

    // 지금 종류의 바꿀 글을 이름에 쓸 수 없는 까닭이다. 쓸 수 있거나 글이 비면 빈 Text다. 부분
    // 일치면 이름의 일부가 되므로 "None"도 쓸 수 있다.
    Text ReplaceProblem() const noexcept;

    // 바뀐 것이 없어도 모든 에셋을 다시 읽는다.
    void Refresh() noexcept;
    // 결과가 조건이나 에셋보다 낡았는지다. 앞의 Update가 실패했으면 에셋이나 조건이 바뀔 때까지
    // 거짓이다.
    bool IsStale() const noexcept;
    // 낡았으면 다시 찾는다. 찾는 글이 비면 에셋을 읽지 않는다. 실패하면 결과가 빈다. 오류:
    // NameFinder의 오류, Release 뒤 NotReady.
    Result<void> Update() noexcept;

    Span<const NameFindResult> Results() const noexcept {
        return results_.View();
    }

    // text가 든 지금 종류의 이름을 out에 더한다(글 차례, MaxNameSuggestions까지). text와 똑같은
    // 이름은 뺀다. text가 비면 처음부터다. 오류: NameFinder의 오류, 할당 실패, Release 뒤 NotReady.
    Result<void> Suggest(StringView text, Array<String>& out) noexcept;

private:
    NameFindSettings& Current() noexcept {
        return settings_[static_cast<usize>(kind_)];
    }

    void Set(bool& field, bool on) noexcept;
    // 지금 종류의 이름을 최신으로 모은다. 오류: NameFinder의 오류.
    Result<void> Collect() noexcept;

    Allocator& allocator_;
    // Release 뒤에는 null이고 finder_를 쓰지 않는다.
    EditorPackageSet* packages_;
    NameFinder finder_;
    AnimationNameKind kind_ = AnimationNameKind::Curve;
    // 종류의 차례다.
    NameFindSettings settings_[AnimationNameKindCount];
    Array<NameFindResult> results_;
    // 제안할 이름이다. 물을 때 채우고, 다시 모으면 비운다.
    Array<NameTextId> names_;
    bool namesReady_ = false;
    bool dirty_ = true;
    uint64 stamp_ = 0;
};

} // namespace rocks::editor
