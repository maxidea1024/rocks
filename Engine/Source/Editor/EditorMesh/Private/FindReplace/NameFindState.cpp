#include "NameFindState.h"

#include "../NoneName.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

static_assert(AnimationNameKindCount == 3, "every name kind needs its own settings");

NameFindState::NameFindState(Allocator& allocator, EditorPackageSet& packages) noexcept
    : allocator_(allocator), packages_(&packages), finder_(allocator, packages),
      settings_{NameFindSettings(allocator), NameFindSettings(allocator),
                NameFindSettings(allocator)},
      results_(allocator), names_(allocator) {
}

void NameFindState::Release() noexcept {
    packages_ = nullptr;
    results_.Clear();
    names_.Clear();
}

NamePool* NameFindState::Names() const noexcept {
    return packages_ != nullptr ? packages_->Registry().Names() : nullptr;
}

void NameFindState::SetKind(AnimationNameKind kind) noexcept {
    if (kind != kind_) {
        kind_ = kind;
        dirty_ = true;
    }
}

Result<void> NameFindState::SetFind(StringView text) noexcept {
    if (Settings().find.View() == text) {
        return Result<void>::Success();
    }

    auto set = Current().find.TryAssign(text);
    dirty_ = dirty_ || set.IsOk();
    return set;
}

Result<void> NameFindState::SetReplace(StringView text) noexcept {
    return Current().replace.TryAssign(text);
}

void NameFindState::Set(bool& field, bool on) noexcept {
    if (field != on) {
        field = on;
        dirty_ = true;
    }
}

void NameFindState::SetMatchCase(bool on) noexcept {
    Set(Current().matchCase, on);
}

void NameFindState::SetWholeWord(bool on) noexcept {
    Set(Current().wholeWord, on);
}

void NameFindState::SetMorphTargets(bool on) noexcept {
    Set(Current().morphTargets, on);
}

void NameFindState::SetMaterials(bool on) noexcept {
    Set(Current().materials, on);
}

void NameFindState::SetSkeleton(AssetId skeleton) noexcept {
    if (Settings().skeleton != skeleton) {
        Current().skeleton = skeleton;
        dirty_ = true;
    }
}

Text NameFindState::ReplaceProblem() const noexcept {
    const StringView replace = Settings().replace.View();
    if (replace.IsEmpty()) {
        return {};
    }

    if (Settings().wholeWord && IsNoneName(replace)) {
        return NoneNameText(replace);
    }

    return IsStorableName(allocator_, replace) ? Text() : UnstorableNameText();
}

void NameFindState::Refresh() noexcept {
    finder_.Invalidate();
    dirty_ = true;
}

bool NameFindState::IsStale() const noexcept {
    return packages_ != nullptr && (dirty_ || stamp_ != finder_.SourceStamp());
}

Result<void> NameFindState::Update() noexcept {
    if (packages_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsStale()) {
        return Result<void>::Success();
    }

    // 실패해도 같은 에셋을 프레임마다 다시 읽지 않는다.
    dirty_ = false;
    stamp_ = finder_.SourceStamp();
    auto found = Collect();
    if (found) {
        found = finder_.Find(Settings(), results_);
    }

    if (!found) {
        results_.Clear();
    }

    return found;
}

Result<void> NameFindState::Collect() noexcept {
    const auto updated = finder_.Update(kind_);
    if (!updated || updated.Value()) {
        names_.Clear();
        namesReady_ = false;
    }

    return updated ? Result<void>::Success() : Result<void>::Failure(updated.Error());
}

Result<void> NameFindState::Suggest(StringView text, Array<String>& out) noexcept {
    if (packages_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 결과는 그대로 둔다. 낡았으면 화면이 다음 프레임에 Update로 다시 찾는다.
    if (auto collected = Collect(); !collected) {
        return collected;
    }

    if (!namesReady_) {
        if (auto collected = finder_.CollectNames(names_); !collected) {
            return collected;
        }

        namesReady_ = true;
    }

    NamePool& names = *Names();
    for (const Name name : names_) {
        const auto lease = names.Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const StringView candidate = lease.Value().View();
        if (candidate == text || !candidate.Contains(text)) {
            continue;
        }

        String copy(allocator_);
        auto added = copy.TryAssign(candidate);
        if (added) {
            added = out.TryPushBack(Move(copy));
        }

        if (!added || out.Size() >= MaxNameSuggestions) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
