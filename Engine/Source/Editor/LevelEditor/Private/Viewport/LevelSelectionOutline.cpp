#include "LevelSelectionOutline.h"

#include "../LevelEditorLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

LevelSelectionOutline::LevelSelectionOutline(Allocator& allocator) noexcept
    : marked_(allocator), desired_(allocator), components_(allocator) {
}

LevelSelectionOutline::~LevelSelectionOutline() noexcept {
    Unbind();
}

Result<void> LevelSelectionOutline::Bind(World* world, EditDocument* document) noexcept {
    // 앞 문서는 레벨이 바뀌며 이미 부서졌다(세션이 닫은 뒤 알린다) — 같은 문서만 풀고, 아니면
    // 잊는다(옛 World의 표시는 렌더 장면과 함께 사라졌다).
    if (document_ != nullptr && document_ == document) {
        Unbind();
    }

    world_ = nullptr;
    document_ = nullptr;
    listening_ = false;
    marked_.Clear();
    if (world == nullptr || document == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = document->Selection().AddListener(*this); !added) {
        return added;
    }

    if (auto added = document->AddListener(*this); !added) {
        document->Selection().RemoveListener(*this);
        return added;
    }

    world_ = world;
    document_ = document;
    listening_ = true;
    Sync();
    return Result<void>::Success();
}

void LevelSelectionOutline::Unbind() noexcept {
    if (listening_) {
        document_->Selection().RemoveListener(*this);
        document_->RemoveListener(*this);
        listening_ = false;
    }

    if (world_ != nullptr) {
        for (const ObjectHandle component : marked_) {
            Mark(component, EditorSelectionMark::None);
        }
    }

    const bool had = !marked_.IsEmpty();
    marked_.Clear();
    world_ = nullptr;
    document_ = nullptr;
    if (had) {
        changed_.ExecuteIfBound();
    }
}

void LevelSelectionOutline::SetSink(LevelSelectionMarkSink&& sink) noexcept {
    sink_ = Move(sink);
}

void LevelSelectionOutline::SetOnChanged(Delegate<void()>&& changed) noexcept {
    changed_ = Move(changed);
}

void LevelSelectionOutline::Sync() noexcept {
    if (world_ == nullptr || document_ == nullptr) {
        return;
    }

    if (!CollectDesired(desired_)) {
        return;
    }

    // 둘 다 handle 순이라 나란히 훑으면 차이가 나온다(문서가 바뀔 때마다 부르므로 선택이 많아도
    // 싸야 한다).
    algo::Sort(desired_.View(), &ObjectHandleLess);
    bool changed = false;
    usize before = 0;
    usize after = 0;
    while (before < marked_.Size() || after < desired_.Size()) {
        if (after == desired_.Size() ||
            (before < marked_.Size() && ObjectHandleLess(marked_[before], desired_[after]))) {
            Mark(marked_[before], EditorSelectionMark::None);
            ++before;
            changed = true;
        } else if (before == marked_.Size() || ObjectHandleLess(desired_[after], marked_[before])) {
            Mark(desired_[after], EditorSelectionMark::Selected);
            ++after;
            changed = true;
        } else {
            ++before;
            ++after;
        }
    }

    if (!changed) {
        return;
    }

    if (auto copied = marked_.TryResize(desired_.Size()); !copied) {
        // 표시는 보냈지만 집합을 쥐지 못했다 — 다음 Sync가 다시 맞추도록 비운다(모두 None으로).
        Log::Warning(LogLevelEditor, "The selection outline lost track of its marks ({Error})",
                     ErrorCodeName(copied.Error()));
        for (const ObjectHandle component : desired_) {
            Mark(component, EditorSelectionMark::None);
        }

        marked_.Clear();
    } else {
        for (usize index = 0; index < desired_.Size(); ++index) {
            marked_[index] = desired_[index];
        }
    }

    changed_.ExecuteIfBound();
}

void LevelSelectionOutline::OnSelectionChanged(const SelectionSet&,
                                               const SelectionEvent&) noexcept {
    Sync();
}

void LevelSelectionOutline::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    // 선택된 actor의 컴포넌트가 바뀌었을 수 있다(더하기·빼기 — 42.9절 5).
    Sync();
}

void LevelSelectionOutline::Mark(ObjectHandle component, EditorSelectionMark mark) noexcept {
    if (sink_.IsBound()) {
        sink_.Execute(component, mark);
        return;
    }

    if (auto* scene = world_->GetSubsystem<RenderSceneSubsystem>(); scene != nullptr) {
        scene->SetEditorSelection(component, mark);
    }
}

bool LevelSelectionOutline::CollectDesired(Array<ObjectHandle>& out) noexcept {
    out.Clear();
    for (const ObjectHandle actor : document_->Selection().Elements()) {
        // 파괴 대기 actor는 화면에서 곧 사라진다.
        if (world_->IsPendingDestroy(actor)) {
            continue;
        }

        components_.Clear();
        auto count = world_->GetComponents(actor, {});
        if (!count) {
            // 이 World의 actor가 아니다(Level의 WorldSettings가 아닌 다른 원소 — 건너뛴다).
            continue;
        }

        if (auto resized = components_.TryResize(count.Value()); !resized) {
            Log::Warning(LogLevelEditor,
                         "The selection outline could not list components ({Error})",
                         ErrorCodeName(resized.Error()));
            return false;
        }

        count = world_->GetComponents(actor, components_.View());
        if (!count) {
            continue;
        }

        for (const ObjectHandle component : components_) {
            if (world_->IsPendingDestroy(component)) {
                continue;
            }

            // 프리미티브가 아니면(SceneComponent·광원 등) 그릴 외곽선이 없다.
            auto primitive = world_->With<PrimitiveComponent>(
                component, [](PrimitiveComponent&) noexcept { return true; });
            if (!primitive) {
                continue;
            }

            if (auto pushed = out.TryPushBack(component); !pushed) {
                Log::Warning(LogLevelEditor,
                             "The selection outline could not gather components ({Error})",
                             ErrorCodeName(pushed.Error()));
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::editor
