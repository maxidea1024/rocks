#include <Renderer/PolyteSectionTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteDisplacement.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace polyte_section_table_file {

// 이 행이 가져야 할 줄 수다. 지금 대체 메시로 그리는 행도 줄을 가져서 자리가 바뀌지 않는다.
uint32 WantedCount(const RenderScene& scene, uint32 row, const RenderMeshTable& meshes) noexcept {
    if (!scene.IsRowAlive(row) || !IsPolyteKind(scene.Kind(row))) {
        return 0;
    }

    const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
    return mesh != nullptr && mesh->polyteRow != NoPolyteMesh
               ? static_cast<uint32>(scene.SectionMaterials(row).Size())
               : 0;
}

// 섹션마다 상태 하나와 그 앞에 두는 값(UV 밀도, 변위가 사라지는 깊이)의 word다.
constexpr uint32 ElementsOf(uint32 sections) noexcept {
    return sections * (1u + polyte_layout::PolyteSectionValueWords);
}

constexpr uint32 ValuesOf(uint32 sections) noexcept {
    return sections * polyte_layout::PolyteSectionValueWords;
}

// 줄이 first에서 시작할 때 섹션 값의 첫 자리다.
constexpr uint32 ValuePlaceOf(uint32 first, uint32 section) noexcept {
    return first - ValuesOf(section + 1u);
}

// 변위만 쓰는 머티리얼이다. WPO와 마스크는 변위가 없어도 머티리얼이 래스터해야 한다.
bool OnlyDisplaces(const RenderMaterial* material) noexcept {
    return material != nullptr && material->traits.usesDisplacement && !material->traits.usesWpo &&
           !material->traits.usesOpacityMask;
}

// 깊이를 머티리얼이 정하는 까닭이 거리로 꺼지는 WPO뿐이다(5.7.4절).
bool OnlyOffsets(const RenderMaterial* material) noexcept {
    return material != nullptr && material->traits.usesWpo &&
           !material->traits.alwaysEvaluatesWpo && !material->traits.usesDisplacement &&
           !material->traits.usesOpacityMask && !material->traits.usesPdo;
}

// 변위의 길이가 0이라 어느 view에서도 밀지 않는 머티리얼이다. 보통 섹션으로 적는다(9.4.2절).
bool NeverMoves(const RenderMaterial* material) noexcept {
    return OnlyDisplaces(material) &&
           PolyteDisplacementRangeOf(material->displacement).Reach() <= 0.0f;
}

// 고정 기능 래스터가 대신 그릴 수 있게 되는 깊이다(9.4.2절).
float FlatDepthOf(const RenderMaterial* material) noexcept {
    return OnlyDisplaces(material) ? PolyteFlatDepthOf(material->displacement) : 0.0f;
}

} // namespace polyte_section_table_file

using namespace polyte_section_table_file;

PolyteSectionTable::PolyteSectionTable(Allocator& allocator, uint32 capacity) noexcept
    : rows_(allocator), states_(allocator), bins_(allocator), scratch_(allocator),
      binTable_(allocator), ranges_(allocator, math::Min(capacity, PolyteSectionCapacity)),
      dirty_(allocator), missingShaders_(allocator) {
}

Result<void> PolyteSectionTable::Update(const RenderScene& scene, const RenderMeshTable& meshes,
                                        const RenderMaterialTable& materials,
                                        bool tessellates) noexcept {
    rewritesAll_ = rewritesAll_ || tessellates_ != tessellates;
    tessellates_ = tessellates;
    if (rows_.Size() < scene.RowCount()) {
        if (auto resized = rows_.TryResize(scene.RowCount()); !resized) {
            return resized;
        }
    }

    for (const uint32 sceneRow : scene.ChangedSectionRows()) {
        Row& row = rows_[sceneRow];
        const uint32 count = WantedCount(scene, sceneRow, meshes);
        if (row.count != count) {
            if (auto resized = Resize(row, count); !resized) {
                return resized;
            }
        }

        if (row.count != 0) {
            if (auto written = WriteStates(scene, materials, sceneRow, row); !written) {
                return written;
            }

            if (auto written = WriteUvDensities(scene, meshes, sceneRow, row); !written) {
                return written;
            }
        }
    }

    if (rewritesAll_) {
        // 바뀐 행은 앞에서 이미 적었다. 다시 적어도 값이 같아 올리지 않는다.
        const usize rowCount = math::Min(rows_.Size(), usize{scene.RowCount()});
        for (usize index = 0; index < rowCount; ++index) {
            if (rows_[index].count == 0) {
                continue;
            }

            if (auto written =
                    WriteStates(scene, materials, static_cast<uint32>(index), rows_[index]);
                !written) {
                return written;
            }
        }

        rewritesAll_ = false;
    }

    return dirty_.BuildRanges(static_cast<uint32>(states_.Size()));
}

bool PolyteSectionTable::DrawsFlatEverywhere(const RenderMaterial* material) const noexcept {
    return NeverMoves(material) || (!tessellates_ && OnlyDisplaces(material));
}

Result<void> PolyteSectionTable::Resize(Row& row, uint32 count) noexcept {
    if (row.count != 0) {
        ReleaseBins(row);
        ranges_.Free(row.first - ValuesOf(row.count), ElementsOf(row.count));
    }

    const bool overflowed = row.overflowed;
    row = {};
    if (count == 0) {
        return Result<void>::Success();
    }

    auto first = ranges_.Allocate(ElementsOf(count));
    if (!first) {
        if (first.Error() != ErrorCode::CapacityExceeded) {
            return Result<void>::Failure(first.Error());
        }

        row.overflowed = true;
        if (!overflowReported_) {
            overflowReported_ = true;
            Log::Warning(LogRenderer,
                         "The Polyte section table is full; further Polyte instances are drawn "
                         "with their fallback meshes (reported once)");
        }

        return Result<void>::Success();
    }

    Array<uint32>* const columns[] = {&states_, &bins_};
    for (Array<uint32>* const values : columns) {
        if (values->Size() < ranges_.Size()) {
            if (auto resized = values->TryResize(ranges_.Size()); !resized) {
                ranges_.Free(first.Value(), ElementsOf(count));
                return resized;
            }
        }
    }

    row.first = first.Value() + ValuesOf(count);
    row.count = count;
    recovered_ = recovered_ || overflowed;
    return Result<void>::Success();
}

void PolyteSectionTable::ReleaseBins(const Row& row) noexcept {
    for (uint32 element = row.first; element < row.first + row.count; ++element) {
        binTable_.Release(bins_[element]);
        bins_[element] = 0;
    }
}

// key가 null이면 base pass에 그리지 않는 섹션이다. 새 번호를 먼저 얻어, 같은 키는 번호가 그대로다.
Result<void> PolyteSectionTable::AssignBin(uint32 element, const PolyteShadingKey* key,
                                           Row& row) noexcept {
    uint32 number = 0;
    if (key != nullptr) {
        auto acquired = binTable_.Acquire(*key);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        number = acquired.Value();
        if (number == 0) {
            row.drawable = false;
            if (!binOverflowReported_) {
                binOverflowReported_ = true;
                Log::Warning(LogRenderer,
                             "Polyte has no free shading bin; further materials are drawn with "
                             "the fallback meshes of their instances (reported once)");
            }
        }
    }

    binTable_.Release(bins_[element]);
    bins_[element] = number;
    return Result<void>::Success();
}

Result<void> PolyteSectionTable::NoteMissingShaders(RenderMaterialId material) noexcept {
    for (const RenderMaterialId noted : missingShaders_) {
        if (noted == material) {
            return Result<void>::Success();
        }
    }

    return missingShaders_.TryPushBack(material);
}

void PolyteSectionTable::ReportMissingShaders(const RenderMaterialTable& materials) noexcept {
    for (; reportedShaders_ < missingShaders_.Size(); ++reportedShaders_) {
        const RenderMaterialId id = missingShaders_[reportedShaders_];
        // 적은 뒤에 사라졌거나 셰이더를 얻은 머티리얼은 알리지 않는다.
        const RenderMaterial* const material = materials.Find(id);
        if (material == nullptr || material->polyteShaders) {
            continue;
        }

        Log::Warning(LogRenderer,
                     "Render material {Index}:{Generation} has no Polyte shaders; meshes that use "
                     "it are drawn with their fallback meshes (cook with a target profile that "
                     "enables polyte)",
                     id.slot.index, id.slot.generation);
    }
}

Result<void> PolyteSectionTable::SetElement(uint32 element, uint32 value) noexcept {
    if (states_[element] == value) {
        return Result<void>::Success();
    }

    // 표시가 실패하면 값도 그대로 두어 다음에 다시 바뀐 것으로 본다.
    if (auto marked = dirty_.Mark(element); !marked) {
        return marked;
    }

    states_[element] = value;
    return Result<void>::Success();
}

Result<void> PolyteSectionTable::WriteUvDensities(const RenderScene& scene,
                                                  const RenderMeshTable& meshes, uint32 sceneRow,
                                                  const Row& row) noexcept {
    constexpr uint32 Words = polyte_layout::PolyteSectionDensityWords;
    const RenderMesh* const mesh = meshes.Find(scene.Mesh(sceneRow));
    const Span<const uint32> densities =
        mesh != nullptr ? mesh->polyteUvDensities.View() : Span<const uint32>();
    for (uint32 section = 0; section < row.count; ++section) {
        for (uint32 word = 0; word < Words; ++word) {
            const usize at = usize{section} * Words + word;
            if (auto written = SetElement(ValuePlaceOf(row.first, section) + word,
                                          at < densities.Size() ? densities[at] : 0u);
                !written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PolyteSectionTable::WriteStates(const RenderScene& scene,
                                             const RenderMaterialTable& materials, uint32 sceneRow,
                                             Row& row) noexcept {
    scratch_.Clear();
    if (auto resized = scratch_.TryResize(row.count); !resized) {
        return resized;
    }

    row.drawable = true;
    const BasePassDrawState drawState = BasePassDrawStateOf(scene.Flags(sceneRow));
    const bool drawsBackFaces = scene.DrawsBackFaces(sceneRow);
    uint32 shaded = 0;
    for (const DrawItemKey& item : scene.PolyteDrawItems(sceneRow)) {
        if (item.pass == MeshPass::BasePass) {
            // 항목은 섹션 차례이고 섹션마다 하나다. 사이의 섹션은 base pass에 그리지 않는다.
            for (; shaded < item.section; ++shaded) {
                if (auto assigned = AssignBin(row.first + shaded, nullptr, row); !assigned) {
                    return assigned;
                }
            }

            const PolyteShadingKey key{item.material, drawState, item.lightmapAtlas};
            if (auto assigned = AssignBin(row.first + shaded, &key, row); !assigned) {
                return assigned;
            }

            const RenderMaterial* const material = materials.Find(item.material);
            if (material != nullptr && !material->polyteShaders) {
                row.drawable = false;
                if (auto noted = NoteMissingShaders(item.material); !noted) {
                    return noted;
                }
            }

            const uint32 flatDepth =
                ValuePlaceOf(row.first, item.section) + polyte_layout::PolyteSectionFlatDepthWord;
            if (auto written =
                    SetElement(flatDepth, platform::BitCast<uint32>(FlatDepthOf(material)));
                !written) {
                return written;
            }

            ++shaded;
            scratch_[item.section] |= drawsBackFaces || item.cull == graphics::CullMode::None
                                          ? polyte_layout::PolyteSectionTwoSided
                                          : 0u;
            // velocity 항목으로 정하면 Masked 섹션이 빠진다. 그 항목은 머티리얼 velocity이지만
            // Polyte는 Masked만으로 머티리얼 velocity를 그리지 않는다.
            scratch_[item.section] |= material != nullptr && material->traits.hasPixelAnimation
                                          ? polyte_layout::PolyteSectionPixelAnimation
                                          : 0u;
            // 미는 표면은 다른 pass가 깊이를 머티리얼로 그리는지와 상관없이 스스로 래스터한다.
            scratch_[item.section] |= material != nullptr && material->traits.usesDisplacement &&
                                              !DrawsFlatEverywhere(material)
                                          ? polyte_layout::PolyteSectionDisplaced |
                                                polyte_layout::PolyteSectionMaterialRaster
                                          : 0u;
        } else if (item.pass == MeshPass::MaterialDepth &&
                   !DrawsFlatEverywhere(materials.Find(item.material))) {
            scratch_[item.section] |=
                polyte_layout::PolyteSectionMaterialRaster |
                (OnlyOffsets(materials.Find(item.material)) ? polyte_layout::PolyteSectionOffsets
                                                            : 0u);
        }
    }

    for (; shaded < row.count; ++shaded) {
        if (auto assigned = AssignBin(row.first + shaded, nullptr, row); !assigned) {
            return assigned;
        }
    }

    // 숨긴 섹션은 그리기 항목이 없다. Polyte는 cluster를 메시 전체로 그리므로 표의 bit로 뺀다.
    const Span<const RenderScene::SectionState> sectionStates = scene.SectionStates(sceneRow);
    for (uint32 section = 0; section < row.count; ++section) {
        const uint32 element = row.first + section;
        const RenderScene::SectionState& state = sectionStates[section];
        scratch_[section] |= state.IsDrawn() ? 0u : polyte_layout::PolyteSectionHidden;
        scratch_[section] |= state.CastsShadow() ? 0u : polyte_layout::PolyteSectionNoShadow;
        scratch_[section] |= (state.flags & RenderSectionNotOutlined) != 0
                                 ? polyte_layout::PolyteSectionNotOutlined
                                 : 0u;
        scratch_[section] |= bins_[element] << polyte_layout::PolyteSectionBinShift;
        if (auto written = SetElement(element, scratch_[section]); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

uint32 PolyteSectionTable::StartOf(uint32 sceneRow) const noexcept {
    return sceneRow < rows_.Size() && rows_[sceneRow].count != 0 ? rows_[sceneRow].first + 1u : 0u;
}

Span<const uint32> PolyteSectionTable::BinsOf(uint32 sceneRow) const noexcept {
    if (sceneRow >= rows_.Size() || rows_[sceneRow].count == 0) {
        return {};
    }

    return bins_.View().Slice(rows_[sceneRow].first, rows_[sceneRow].count);
}

bool PolyteSectionTable::IsDrawable(uint32 sceneRow) const noexcept {
    return sceneRow < rows_.Size() && rows_[sceneRow].count != 0 && rows_[sceneRow].drawable;
}

} // namespace rocks::render
