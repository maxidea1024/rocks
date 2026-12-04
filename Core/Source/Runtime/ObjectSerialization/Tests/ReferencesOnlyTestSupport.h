#pragma once

#include <Core/Memory/Allocator.h>
#include <ObjectSerialization/ObjectGraph.h>

// 참조만 저장(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.6절 LP3f) 시험 공용 도구다. 값
// 종류마다 시험(Optional·Map·StaticArray·InstancedStruct·이벤트 바인딩 등)이 자기 장면에서 부른다.
namespace rocks::test::references_only {

// root에서 Include로 보통 저장과 참조만 저장(노드 표 없음)을 해 노드 목록과 외부 참조 목록이 같은지
// 본다. 참조를 담는 필드를 참조만 저장이 건너뛰면 Include가 그 대상을 찾지 못해 노드 수가 줄어든다.
// nodes가 있으면 노드 수를 담는다(장면이 실제로 참조를 따라갔는지 호출자가 본다).
//
// 사용 예:
//   usize nodes = 0;
//   CHECK(references_only::MatchesFullSave(allocator, source, root.Handle(), {}, &nodes));
//   CHECK(nodes == 3);
inline bool MatchesFullSave(Allocator& allocator, ObjectRegistry& registry, ObjectHandle root,
                            ObjectGraphSaveOptions options = {}, usize* nodes = nullptr) noexcept {
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = false;
    const ObjectHandle set[] = {root};
    auto full = SaveObjectGraphSet(allocator, registry, registry.OwnerAccess(), set, options);
    options.referencesOnly = true;
    auto only = SaveObjectGraphSet(allocator, registry, registry.OwnerAccess(), set, options);
    if (!full || !only || only.Value().Bytes().Size() != 0) {
        return false;
    }

    const Span<const ObjectHandle> left = full.Value().Nodes();
    const Span<const ObjectHandle> right = only.Value().Nodes();
    if (left.Size() != right.Size() ||
        full.Value().Externals().Size() != only.Value().Externals().Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    for (usize index = 0; index < full.Value().Externals().Size(); ++index) {
        const GraphExternal& a = full.Value().Externals()[index];
        const GraphExternal& b = only.Value().Externals()[index];
        if (a.target != b.target || a.occurrences != b.occurrences ||
            a.commonFlags != b.commonFlags || a.required != b.required) {
            return false;
        }
    }

    if (nodes != nullptr) {
        *nodes = left.Size();
    }

    return true;
}

} // namespace rocks::test::references_only
