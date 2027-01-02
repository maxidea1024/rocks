#pragma once

#include "MeshDetailsApplyTestSupport.h"

// 스킨 메시의 LOD 행을 보는 시험이 함께 쓰는 자리다(Docs/Design/MeshEditor 19.10절,
// MeshAnimationAssets 6.9.5절).
namespace mesh_details_test {

inline constexpr StringView SkeletalLodFields[] = {"sourceLods"};

struct SkeletalLods : Sections {
    explicit SkeletalLods(Scene& scene, bool reduction = true,
                          editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : Sections(scene, MeshEditorKind::Skeletal, true, reduction, nullptr, nullptr, extensions),
          scene(scene) {
    }

    uint64 ReductionKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("ReductionSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    uint64 SettingsKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("SkeletalMesh/LOD Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    SharedPtr<ui::Element> Buttons(uint32 lod) noexcept {
        return Cell(KeyOf(lod, "LODButtons"));
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }

    SkeletalMeshReductionSettings Stored(usize lod) noexcept {
        SkeletalMeshReductionSettings value;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.sourceLods[lod].reduction;
            return true;
        }));
        return value;
    }

    usize LodsInMesh() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            count = mesh.sourceLods.Size();
            return true;
        }));
        return count;
    }

    bool HasSource(usize lod) noexcept {
        bool has = false;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            has = mesh.sourceLods[lod].hasSource;
            return true;
        }));
        return has;
    }

    // 섹션 정보에 적힌 LOD lod의 항목 수다.
    usize OwnEntries(int32 lod) noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
                count += entry.lod == lod ? 1 : 0;
            }

            return true;
        }));
        return count;
    }

    bool StagePercent(uint32 lod, float percent) noexcept {
        const SkeletalMeshReductionSettings* now = layout->FindSkeletalReduction(lod);
        if (now == nullptr) {
            return false;
        }

        SkeletalMeshReductionSettings next = *now;
        next.percentTriangles = percent;
        return layout->StageSkeletalReduction(lod, next);
    }

    bool Undo() noexcept {
        const bool done = scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    bool Redo() noexcept {
        const bool done = scene.commands.Redo(scene.Header(scene.bodyDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    Scene& scene;
};

inline ui::Button* FindButton(const SharedPtr<ui::Element>& cell, StringView text) noexcept {
    return FindPart<ui::Button>(cell.Get(), [text](ui::Button& button) noexcept {
        return FindText(&button, text) != nullptr;
    });
}

} // namespace mesh_details_test
