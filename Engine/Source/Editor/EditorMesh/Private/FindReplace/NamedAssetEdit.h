#pragma once

#include <AnimationTools/AnimationNameEditing.h>
#include <AnimationTools/NameMatch.h>
#include <AnimationTools/NameReplacePlan.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorMaterial/MaterialParameterEditor.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

} // namespace rocks

namespace rocks::editor {

// 찾은 이름을 어떻게 고칠지다(Docs/Design/MeshEditor 17.12절 MX9h3).
struct NameEditRule {
    AnimationNameKind kind = AnimationNameKind::Curve;
    NameMatch match{};
    // 바꿀 글이다. remove면 보지 않는다.
    StringView replace{};
    bool remove = false;
    // 스킨 메시의 morph target도 고친다. 커브일 때만 쓴다.
    bool morphTargets = false;
};

// 열린 에셋 하나를 고치는 계획이다(17.12절 MX9h1 4). Plan이 고치지 않고 정하고, Apply가 실행 취소
// 기록 안에서 고친다. 머티리얼은 parameters만 채운다: 고치는 것은 MaterialParameterEditor다.
//
// 사용 예:
//   NamedAssetEdit edit(allocator, asset);
//   ROCKS_RETURN_IF_ERROR(edit.Plan(registry, access, object, rule));
//   if (edit.Count() != 0) { ... EditRecorded의 write에서 edit.Apply(registry, access) ... }
class NamedAssetEdit final {
public:
    NamedAssetEdit(Allocator& allocator, AssetId asset) noexcept;

    // object의 맞는 이름마다 새 이름이나 지울 것을 정한다. 이름을 갖지 않는 형식이면 비어 있다.
    // 오류: 객체를 읽지 못함, 이름과 할당의 오류.
    Result<void> Plan(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, const NameEditRule& rule) noexcept;
    // 계획대로 고친다. 오류: 객체를 쓰지 못함, 이름과 할당의 오류(일부만 고쳤을 수 있다).
    Result<void> Apply(ObjectRegistry& registry, const ObjectAccessContext& access) const noexcept;

    AssetId Asset() const noexcept {
        return asset_;
    }

    ObjectHandle Object() const noexcept {
        return object_;
    }

    bool IsMaterial() const noexcept;

    Span<const MaterialParameterChange> Parameters() const noexcept {
        return parameters_.View();
    }

    // 고칠 이름의 수다.
    usize Count() const noexcept;
    // 바꾸지 못하는 이름의 수다. 까닭은 Plan이 Warning으로 남긴다.
    usize RefusedCount() const noexcept {
        return names_.Refusals().Size() + morphs_.Refusals().Size();
    }

private:
    // reserved는 바꾸지 않지만 겹치면 안 되는 이름이다.
    Result<void> PlanNames(NamePool& pool, Span<const Name> source, const NameEditRule& rule,
                           bool allowsUsed, Span<const Name> reserved = {}) noexcept;
    Result<void> PlanMesh(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const NameEditRule& rule) noexcept;
    Result<void> PlanMaterial(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const NameEditRule& rule) noexcept;
    void LogRefusals(NamePool& pool, const NameReplacePlan& plan) const noexcept;

    Allocator& allocator_;
    AssetId asset_;
    ObjectHandle object_{};
    TypeId type_{};
    AnimationNameKind kind_ = AnimationNameKind::Curve;
    bool remove_ = false;
    // 바꾸면 계획을, 지우면 목록을 쓴다.
    NameReplacePlan names_;
    NameReplacePlan morphs_;
    Array<Name> removedNames_;
    Array<Name> removedMorphs_;
    Array<MaterialParameterChange> parameters_;
};

} // namespace rocks::editor
