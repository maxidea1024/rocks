#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"
#include "MeshEditorCVars.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <MeshTools/MeshSectionEditing.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

namespace rocks::editor {

namespace {

const SkeletalMeshClothBinding* FindBinding(const Array<SkeletalMeshClothBinding>& bindings,
                                            uint32 section) noexcept {
    for (const SkeletalMeshClothBinding& one : bindings) {
        if (one.section == section) {
            return &one;
        }
    }

    return nullptr;
}

// 생성 LOD인지다(정적·스킨 메시 공용 이름).
bool IsLodGenerated(const StaticMesh& mesh, uint32 lod) noexcept {
    return IsStaticMeshLodGenerated(mesh.sourceLods[lod]);
}

bool IsLodGenerated(const SkeletalMesh& mesh, uint32 lod) noexcept {
    return IsSkeletalMeshLodGenerated(mesh.sourceLods[lod], static_cast<int32>(lod));
}

// 섹션 값을 읽을 LOD다(정적·스킨 메시 공용 이름).
uint32 SectionLodOf(const StaticMesh& mesh, uint32 lod) noexcept {
    return StaticMeshSectionLod(mesh, lod);
}

uint32 SectionLodOf(const SkeletalMesh& mesh, uint32 lod) noexcept {
    return SkeletalMeshSectionLod(mesh, lod);
}

} // namespace

bool MeshDetailsLayout::Shape::SameRows(const Shape& other) const noexcept {
    // 상한을 넘는지에 따라 Polyte 범주가 기본 필드 행으로 보인다(18.7절 7).
    if ((displacement.Size() > MaxDisplacementMaps) !=
        (other.displacement.Size() > MaxDisplacementMaps)) {
        return false;
    }

    if (slots != other.slots || overlay.Size() != other.overlay.Size() ||
        lods.Size() != other.lods.Size() || cloths.Size() != other.cloths.Size()) {
        return false;
    }

    // 천 이름과 통계는 Clothing 범주의 행과 콤보 글이다.
    for (usize index = 0; index < cloths.Size(); ++index) {
        const ClothState& left = cloths[index];
        const ClothState& right = other.cloths[index];
        if (left.name != right.name || left.lods.Size() != right.lods.Size()) {
            return false;
        }

        for (usize lod = 0; lod < left.lods.Size(); ++lod) {
            if (!(left.lods[lod] == right.lods[lod])) {
                return false;
            }
        }
    }

    for (usize index = 0; index < overlay.Size(); ++index) {
        if (overlay[index] != other.overlay[index]) {
            return false;
        }
    }

    for (usize index = 0; index < lods.Size(); ++index) {
        const LodState& left = lods[index];
        const LodState& right = other.lods[index];
        if (left.generated != right.generated || left.hasSource != right.hasSource ||
            left.hasGeometry != right.hasGeometry || left.hasData != right.hasData ||
            left.showsReduction != right.showsReduction || left.showsBuild != right.showsBuild ||
            left.importRoot.View() != right.importRoot.View() ||
            left.importPath.View() != right.importPath.View() ||
            left.sections.Size() != right.sections.Size()) {
            return false;
        }

        for (usize section = 0; section < left.sections.Size(); ++section) {
            if (left.sections[section].info.disabled != right.sections[section].info.disabled ||
                !(left.sections[section].material == right.sections[section].material)) {
                return false;
            }
        }
    }

    return true;
}

MeshDetailsLayout::MeshDetailsLayout(Allocator& allocator) noexcept
    : allocator_(allocator), shape_(allocator), lodNames_(allocator), slotWidgets_(allocator),
      sectionWidgets_(allocator), buildWidgets_(allocator), reductionWidgets_(allocator),
      displacementWidgets_(allocator), headerWidgets_(allocator), stagedBuilds_(allocator),
      stagedSettings_(allocator), stagedDisplacement_(allocator), builtLods_(allocator),
      lodUnchecked_(allocator) {
}

MeshDetailsLayout::~MeshDetailsLayout() noexcept {
    Release();
}

Result<void> MeshDetailsLayout::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull() ||
        args.preview == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto heard = args.preview->OnChanged().TryAddRaw(this, &MeshDetailsLayout::OnPreviewChanged);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    if (auto added = args.document->AddListener(*this); !added) {
        (void)args.preview->OnChanged().Remove(heard.Value());
        return added;
    }

    if (auto added = args.document->History().AddListener(*this); !added) {
        args.document->RemoveListener(*this);
        (void)args.preview->OnChanged().Remove(heard.Value());
        return added;
    }

    if (auto added = args.document->History().AddClosingListener(*this); !added) {
        args.document->History().RemoveListener(*this);
        args.document->RemoveListener(*this);
        (void)args.preview->OnChanged().Remove(heard.Value());
        return added;
    }

    preview_ = args.preview;
    previewChanged_ = heard.Value();

    kind_ = args.kind;
    document_ = args.document;
    mesh_ = args.mesh;
    target_.Set(args.kind, *args.document, *args.commands, args.mesh);
    reductionAvailable_ = args.reductionAvailable;
    lodImport_ = args.lodImport;
    extensions_ = args.extensions;
    window_ = args.window;
    started_ = true;
    // 닫혀 있는 동안 에셋이 바뀌었을 수 있다.
    FollowLodSettings();
    return Result<void>::Success();
}

void MeshDetailsLayout::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    document_->History().RemoveClosingListener(*this);
    document_->History().RemoveListener(*this);
    document_->RemoveListener(*this);
    document_ = nullptr;
    (void)preview_->OnChanged().Remove(previewChanged_);
    preview_ = nullptr;
    lodImport_ = nullptr;
    extensions_ = nullptr;
    window_ = nullptr;
    target_.Reset();
    refresh_ = InspectorRefreshRequest();
    slotWidgets_.Clear();
    sectionWidgets_.Clear();
    buildWidgets_.Clear();
    applyButton_ = {};
    autoScreenSizeCheck_ = {};
    lodCountBox_ = {};
    lodGroupCombo_ = {};
    lodImportCombo_ = {};
    lodSettingsBox_ = {};
    generateLodSettingsButton_ = {};
    followError_ = ErrorCode::None;
    shownLockedLods_ = 0;
    profileReader_ = {};
    reductionWidgets_.Clear();
    polyteWidgets_ = SettingWidgets{};
    displacementWidgets_.Reset();
    ClearStagedDisplacement();
    headerWidgets_.Clear();
    stagedBuilds_.Clear();
    stagedSettings_.Clear();
    stagedLodCount_.Reset();
    builtLods_.Clear();
    builtLodsCurrent_ = {};
    closeReply_ = {};
    CloseMeshDialog(dialog_);

    rowUi_ = InspectorRowUi{};
}

Result<void> MeshDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 짓기마다 UI 재료·다시 짓기 요청·에셋 문맥을 다시 읽는다(지난 짓기의 값을 쥐지 않는다).
    rowUi_ = layout.RowUi();
    assets_ = rowUi_.assets;
    refresh_ = layout.RefreshRequest();
    Shape next(allocator_);
    if (auto read = ReadShape(next, nullptr); !read) {
        return read;
    }

    if (!writing_) {
        DropStaleSettings(shape_, next, SlotEdit{});
    } else if (!beforeWrite_.HasValue()) {
        beforeWrite_ = Move(shape_);
    }

    shape_ = Move(next);
    ++rowGeneration_;
    if (auto dropped = DropMissing(); !dropped) {
        return dropped;
    }

    shownPreviewLod_ = preview_->Lod();
    slotWidgets_.Clear();
    if (!slotWidgets_.TryResize(shape_.slots)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    sectionWidgets_.Clear();
    for (const LodState& lod : shape_.lods) {
        Array<SectionWidgets> widgets(allocator_);
        if (!widgets.TryResize(lod.sections.Size()) ||
            !sectionWidgets_.TryPushBack(Move(widgets))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    buildWidgets_.Clear();
    applyButton_ = {};
    autoScreenSizeCheck_ = {};
    lodCountBox_ = {};
    lodSettingsBox_ = {};
    generateLodSettingsButton_ = {};
    reductionWidgets_.Clear();
    headerWidgets_.Clear();
    if (!buildWidgets_.TryResize(shape_.lods.Size()) ||
        !reductionWidgets_.TryResize(shape_.lods.Size()) ||
        !headerWidgets_.TryResize(shape_.lods.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 슬롯 행·섹션 행이 대신 보이는 필드다.
    for (const StringView field : {StringView("materialSlots"), StringView("sectionInfo")}) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    // 스킨 메시 LOD 설정은 LOD 범주의 경로 행이 보인다(UE HideProperty(LODInfoProperty)). 정적
    // 메시는 AddLodSettingsCategory가 숨긴다.
    if (kind_ == MeshEditorKind::Skeletal) {
        // 천은 Clothing 범주의 묶음이 보인다(12.4절 2 — 설정은 Clothing 탭 몫이다).
        for (const StringView field : {StringView("sourceLods"), StringView("clothing")}) {
            if (auto hidden = layout.HideField(field); !hidden) {
                return hidden;
            }
        }
    } else if (auto hidden = layout.HideField("sockets"); !hidden) {
        // 소켓은 Socket Manager 탭이 보인다(16.5절 6 — UE도 이 필드를 내지 않는다).
        return hidden;
    }

    // 범주 순서(8.4절): 스킨 메시는 UE SortCategories 순서, 정적 메시는 우선순위만.
    if (kind_ == MeshEditorKind::Skeletal) {
        const StringView head[] = {"Material Slots", "LODCustomMode"};
        const StringView tail[] = {
            "LOD Settings", "Clothing",     "Animation",       "Mesh",
            "Mirroring",    "Skin Weights", "Nanite Settings", "Import Settings"};
        Array<String> lodNames(allocator_);
        for (uint32 lod = 0; lod < shape_.lods.Size(); ++lod) {
            StringBuilder<> name(allocator_);
            String copy(allocator_);
            if (!name.TryAppendFormat("LOD{}", lod) || !copy.TryAssign(name.View()) ||
                !lodNames.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        Array<StringView> order(allocator_);
        bool filled = order.TryAppend(Span<const StringView>(head)).IsOk();
        for (const String& name : lodNames) {
            filled = filled && order.TryPushBack(name.View());
        }

        if (!filled || !order.TryAppend(Span<const StringView>(tail))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto sorted = layout.SortCategories(order.View()); !sorted) {
            return sorted;
        }
    } else {
        const StringView defaults[] = {"LOD Settings", "General Settings", "Collision",
                                       "Import Settings"};
        for (const StringView category : defaults) {
            if (auto edited = layout.EditCategory(category, InspectorCategoryPriority::Default);
                !edited) {
                return edited;
            }
        }

        if (auto edited = layout.EditCategory("Navigation", InspectorCategoryPriority::Uncommon);
            !edited) {
            return edited;
        }
    }

    if (auto added = AddRows(layout); !added) {
        return added;
    }

    // 머리 행과 슬롯 행(없으면 No Materials 한 행)이 쓰고 남은 행이다.
    const usize slotRows = 1 + (shape_.slots > 0 ? shape_.slots : 1);
    usize rowsLeft = slotRows < InspectorMaxCustomRows ? InspectorMaxCustomRows - slotRows : 0;
    // Material Slots 바로 뒤다(UE FNaniteSettingsLayout — SetSortOrder(10)).
    if (kind_ == MeshEditorKind::Static) {
        if (auto added = AddPolyteCategory(layout, rowsLeft); !added) {
            return added;
        }
    }

    if (auto added = AddLodPicker(layout, rowsLeft); !added) {
        return added;
    }

    if (kind_ == MeshEditorKind::Static) {
        if (auto added = AddLodSettingsCategory(layout, rowsLeft); !added) {
            return added;
        }
    } else {
        if (auto added = AddSkeletalLodSettings(layout, rowsLeft); !added) {
            return added;
        }

        if (auto added = AddClothing(layout, rowsLeft); !added) {
            return added;
        }
    }

    // 보이는 LOD마다 섹션 자리(적어도 알림 행 하나)와 설정 행을 남겨 둔다.
    usize reserved = 0;
    for (uint32 lod = 0; lod < shape_.lods.Size(); ++lod) {
        reserved += IsLodShown(lod) ? 1 + LodSettingRows(lod) : 0;
    }

    for (uint32 lod = 0; lod < shape_.lods.Size(); ++lod) {
        if (!IsLodShown(lod)) {
            continue;
        }

        reserved -= 1 + LodSettingRows(lod);
        if (auto added = AddLodCategory(layout, lod, reserved, rowsLeft); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

uint32 MeshDetailsLayout::SlotCount() const noexcept {
    return shape_.slots;
}

bool MeshDetailsLayout::IsSlotUsed(uint32 slot) const noexcept {
    return slot < shape_.used.Size() && shape_.used[slot];
}

bool MeshDetailsLayout::CanDeleteSlot(uint32 slot) const noexcept {
    return slot < shape_.slots && shape_.usageKnown && !IsSlotUsed(slot);
}

bool MeshDetailsLayout::IsOverlayShown(uint32 slot) const noexcept {
    return slot < shape_.overlay.Size() && shape_.overlay[slot];
}

void MeshDetailsLayout::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    if (!writing_) {
        ReadMesh(SlotEdit{});
    }
}

void MeshDetailsLayout::ReadMesh(const SlotEdit& slots) noexcept {
    if (!started_) {
        return;
    }

    Shape next(allocator_);
    if (auto read = ReadShape(next, nullptr); !read) {
        Log::Warning(LogEditorMesh, "The mesh details could not read the mesh: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    // 행 구성이 바뀌면 다시 짓는다(UE OnMaterialListDirty·ForceRefreshDetails). 그대로면 값만
    // 맞춘다.
    const bool sameRows = next.SameRows(shape_);
    DropStaleSettings(beforeWrite_.HasValue() ? beforeWrite_.Value() : shape_, next, slots);
    beforeWrite_.Reset();
    shape_ = Move(next);
    if (auto dropped = DropMissing(); !dropped) {
        Warn("clear the marks of missing sections", dropped.Error());
    }

    if (!sameRows) {
        ++rowGeneration_;
        // 다시 짓기는 다음 프레임일 수 있다. 그동안 초점을 잃은 옛 칸이 다른 LOD에 모으지 않게
        // 살아 있는 칸 목록을 비운다.
        for (BuildWidgets& widgets : buildWidgets_) {
            widgets = BuildWidgets{};
        }

        for (SettingWidgets& widgets : reductionWidgets_) {
            widgets = SettingWidgets{};
        }

        for (HeaderWidgets& widgets : headerWidgets_) {
            widgets = HeaderWidgets{};
        }

        polyteWidgets_ = SettingWidgets{};
        displacementWidgets_.Reset();
        lodCountBox_ = {};
        refresh_.Request();
        return;
    }

    SyncWidgets();
}

Result<bool> MeshDetailsLayout::VisitMesh(bool write, const MeshVisitor& visit) const noexcept {
    return target_.Visit(write, visit);
}

Result<MeshDetailsLayout::SourceKey>
MeshDetailsLayout::KeyOf(const MeshSourceData& data) const noexcept {
    const NamePool* pool = document_->History().Registry().Names();
    if (pool == nullptr) {
        return Result<SourceKey>::Failure(ErrorCode::NotReady);
    }

    SourceKey key;
    key.topology = data.topology;
    key.groups = data.polygonGroupCount;
    auto slotName = pool->TryFind(MeshAttributeName::MaterialSlotName);
    if (!slotName) {
        // pool에 없는 이름이면 그 속성을 가진 원본도 없다.
        return slotName.Error() == ErrorCode::NotFound
                   ? Result<SourceKey>::Success(key)
                   : Result<SourceKey>::Failure(slotName.Error());
    }

    for (const MeshAttributeRecord& record : data.attributes) {
        if (record.element == MeshElement::PolygonGroup && record.name == slotName.Value()) {
            key.hasNames = true;
            key.names = record.data;
        }
    }

    return Result<SourceKey>::Success(key);
}

Result<const MeshDetailsLayout::LodNames*>
MeshDetailsLayout::GroupNames(uint32 lod, const MeshSourceData& data) noexcept {
    using NamesResult = Result<const LodNames*>;
    while (lodNames_.Size() <= lod) {
        if (!lodNames_.TryEmplaceBack(allocator_)) {
            return NamesResult::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 원본 정체가 같으면 기억한 이름이다(8.5절 — 원본을 매번 열지 않는다).
    auto key = KeyOf(data);
    if (!key) {
        return NamesResult::Failure(key.Error());
    }

    LodNames& names = lodNames_[lod];
    if (names.loaded && names.key.SameContent(key.Value())) {
        return NamesResult::Success(&names);
    }

    // 막 더해 아직 내용이 없는 LOD다. 읽을 원본이 없으니 묶음도 쓰는 슬롯도 없다(실패가 아니다).
    if (data.topology.IsEmpty() && data.vertexCount == 0 && data.polygonGroupCount == 0) {
        names.names.Clear();
        names.key = key.Value();
        names.readable = true;
        names.loaded = true;
        return NamesResult::Success(&names);
    }

    names.loaded = false;
    names.names.Clear();
    if (auto loaded = LoadGroupNames(data, names.names); !loaded) {
        if (loaded.Error() == ErrorCode::OutOfMemory || loaded.Error() == ErrorCode::NotReady) {
            return NamesResult::Failure(loaded.Error());
        }

        // LOD 하나를 읽지 못해도 슬롯은 보인다(UE와 같다). 쓰는 슬롯을 모르므로 지우기만 끈다.
        Log::Warning(LogEditorMesh,
                     "The mesh details could not read the source of LOD {Lod}: {Error}; deleting "
                     "material slots stays off until the source changes",
                     lod, ErrorCodeName(loaded.Error()));
        names.names.Clear();
        names.key = key.Value();
        names.readable = false;
        names.loaded = true;
        return NamesResult::Success(&names);
    }

    names.key = key.Value();
    names.readable = true;
    names.loaded = true;
    return NamesResult::Success(&names);
}

Result<void> MeshDetailsLayout::LoadGroupNames(const MeshSourceData& data,
                                               Array<String>& out) noexcept {
    MeshSource source(allocator_);
    if (auto loaded = target_.LoadSource(data, source); !loaded) {
        return loaded;
    }

    ++sourceLoads_;
    Array<StringView> views(allocator_);
    if (auto read = ReadGroupSlotNames(source, views); !read) {
        return read;
    }

    for (const StringView view : views) {
        String copy(allocator_);
        if (!copy.TryAssign(view) || !out.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> MeshDetailsLayout::ReadShape(Shape& out,
                                          Array<Array<SectionSlot>>* resolved) noexcept {
    // 메시 값을 먼저 복사해 읽는다(원본 열기는 Borrow 밖 — Package 읽기가 같은 Registry를 쓴다).
    struct SourceLod {
        const MeshSourceData* data = nullptr;
        // 섹션 값을 읽을 LOD다(앞 LOD를 줄인 LOD는 기준 LOD — 18.6절 1·19.7절).
        uint32 sectionLod = 0;
        Array<int32> map;
        Array<SkeletalMeshClothBinding> clothBindings;
        bool generated = false;
        bool hasSource = false;
        bool hasGeometry = false;
        bool showsReduction = false;
        bool showsBuild = false;
        MeshBuildSettings build{};
        MeshSettingValues settings{};
        String importRoot;
        String importPath;
    };

    struct SourceSlot {
        Name imported;
        ObjectHandle material;
        bool overlay = false;
    };

    // 메시 전체의 값이다.
    struct SourceMesh {
        int32 collisionLod = 0;
        bool autoScreenSize = false;
        Name lodGroup;
        VirtualGeometrySettings polyte{};
        Array<ClothState> cloths;
        Array<DisplacementEntry> displacement;
    };

    SourceMesh whole{.lodGroup = {},
                     .cloths = Array<ClothState>(allocator_),
                     .displacement = Array<DisplacementEntry>(allocator_)};
    Array<SourceLod> lods(allocator_);
    Array<MeshSectionInfoEntry> table(allocator_);
    Array<SourceSlot> sourceSlots(allocator_);
    auto copied = VisitMesh(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
            const StructRefArray<MeshMaterialSlot>& slots = *view.slots;
            for (usize index = 0; index < slots.Size(); ++index) {
                const MeshMaterialSlot& slot = slots[index];
                if (!sourceSlots.TryPushBack(
                        {.imported = slot.importedSlotName,
                         .material = slot.material.Handle(),
                         .overlay = !slot.overlayMaterial.Handle().IsNull()})) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }
            }

            const auto copyLods = [&](const auto& mesh) noexcept -> Result<bool> {
                if (!table.TryAppend(mesh.sectionInfo.View())) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                if constexpr (requires { mesh.lodForCollision; }) {
                    whole.collisionLod = mesh.lodForCollision;
                    whole.autoScreenSize = mesh.autoComputeLodScreenSize;
                    whole.lodGroup = mesh.lodGroup;
                    whole.polyte = mesh.virtualGeometry;
                    if (auto maps = CopyDisplacementMaps(mesh, whole.displacement); !maps) {
                        return Result<bool>::Failure(maps.Error());
                    }
                }

                if constexpr (requires { mesh.clothing; }) {
                    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
                        const ClothingData& data = mesh.clothing[index];
                        ClothState cloth(allocator_);
                        cloth.name = data.name;
                        for (const ClothingLod& lod : data.lods) {
                            const ClothSimMesh& sim = lod.simMesh;
                            // 고정 정점 수는 천 편집 함수가 마스크를 바꿀 때마다 다시 센다(MXC3).
                            const uint32 vertices = static_cast<uint32>(sim.positions.Size());
                            const uint32 fixed =
                                math::Clamp(sim.fixedVertexCount, 0, static_cast<int32>(vertices));
                            if (!cloth.lods.TryPushBack(
                                    {.simulatedVertices = vertices - fixed,
                                     .fixedVertices = fixed,
                                     .triangles = static_cast<uint32>(sim.indices.Size() / 3),
                                     .boneWeights = static_cast<uint32>(sim.maxBoneWeights)})) {
                                return Result<bool>::Failure(ErrorCode::OutOfMemory);
                            }
                        }

                        if (!whole.cloths.TryPushBack(Move(cloth))) {
                            return Result<bool>::Failure(ErrorCode::OutOfMemory);
                        }
                    }
                }

                for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
                    SourceLod entry{.data = SectionSourceOf(mesh, lod),
                                    .sectionLod = SectionLodOf(mesh, lod),
                                    .map = Array<int32>(allocator_),
                                    .clothBindings = Array<SkeletalMeshClothBinding>(allocator_),
                                    .generated = IsLodGenerated(mesh, lod),
                                    .hasSource = mesh.sourceLods[lod].hasSource,
                                    .hasGeometry = mesh.sourceLods[lod].hasSource ||
                                                   mesh.sourceLods[lod].hasBakedSource,
                                    .importRoot = String(allocator_),
                                    .importPath = String(allocator_)};
                    const MeshLodImportFile& file = mesh.sourceLods[lod].importFile;
                    if (!entry.importRoot.TryAssign(file.root.View()) ||
                        !entry.importPath.TryAssign(file.path.View())) {
                        return Result<bool>::Failure(ErrorCode::OutOfMemory);
                    }

                    if constexpr (requires { mesh.sourceLods[lod].lodMaterialMap; }) {
                        // 원본 없이 자기 자신을 줄이는 LOD는 다시 만들 수 없다(UE
                        // LodCannotRegenerate). 빌드 설정은 원본을 그대로 쓰거나 자기 원본을 줄이는
                        // LOD에만 있다.
                        const bool inlineReduced =
                            mesh.sourceLods[lod].reduction.baseLod == static_cast<int32>(lod);
                        entry.showsReduction =
                            reductionAvailable_ && (entry.hasSource || !inlineReduced);
                        entry.showsBuild = entry.hasSource && (!entry.generated || inlineReduced);
                        entry.settings.skeletalReduction = mesh.sourceLods[lod].reduction;
                        if (!entry.map.TryAppend(mesh.sourceLods[lod].lodMaterialMap.View())) {
                            return Result<bool>::Failure(ErrorCode::OutOfMemory);
                        }

                        if (!entry.clothBindings.TryAppend(
                                mesh.sourceLods[lod].clothBindings.View())) {
                            return Result<bool>::Failure(ErrorCode::OutOfMemory);
                        }
                    } else {
                        // UE는 원본(mesh description)이 있는 LOD에만 빌드 묶음을 둔다(S 3968행).
                        entry.showsBuild = entry.hasSource;
                        entry.build = mesh.sourceLods[lod].build;
                        // 줄일 것이 있는 LOD다(18.3절 1).
                        entry.showsReduction = reductionAvailable_ && (lod > 0 || entry.hasSource);
                        entry.settings.reduction = mesh.sourceLods[lod].reduction;
                    }

                    if (!lods.TryPushBack(Move(entry))) {
                        return Result<bool>::Failure(ErrorCode::OutOfMemory);
                    }
                }

                return Result<bool>::Success(false);
            };
            return view.staticMesh != nullptr ? copyLods(*view.staticMesh)
                                              : copyLods(*view.skeletalMesh);
        }));
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    NamePool* pool = document_->History().Registry().Names();
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<NameLease> leases(allocator_);
    Array<StringView> slotNames(allocator_);
    for (const SourceSlot& slot : sourceSlots) {
        auto lease = pool->Acquire(slot.imported);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const StringView view = lease.Value().View();
        if (!leases.TryPushBack(Move(lease.Value())) || !slotNames.TryPushBack(view)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const uint32 slotCount = static_cast<uint32>(sourceSlots.Size());
    out.slots = slotCount;
    out.usageKnown = true;
    out.collisionLod = whole.collisionLod;
    out.autoScreenSize = whole.autoScreenSize;
    out.lodGroup = whole.lodGroup;
    out.polyte.polyte = whole.polyte;
    out.cloths = Move(whole.cloths);
    IdentifyDisplacementTextures(whole.displacement);
    out.displacement = Move(whole.displacement);
    out.used.Clear();
    out.overlay.Clear();
    out.lods.Clear();
    if (!out.used.TryResize(slotCount) || !out.overlay.TryReserve(slotCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const bool overlayFlag = MeshOverlayCVarOn(kind_);
    for (uint32 slot = 0; slot < slotCount; ++slot) {
        out.used[slot] = false;
        (void)out.overlay.TryPushBack(overlayFlag || sourceSlots[slot].overlay);
    }

    if (resolved != nullptr) {
        resolved->Clear();
    }

    // 사용 표(UE MaterialUsedMap — 8.5절): 원본 있는 LOD마다 섹션 유효 슬롯이다.
    Array<SectionSlot> sections(allocator_);
    Array<SectionSlot> defaults(allocator_);
    for (uint32 lod = 0; lod < lods.Size(); ++lod) {
        sections.Clear();
        auto emplaced = out.lods.TryEmplaceBack(allocator_);
        if (!emplaced) {
            return Result<void>::Failure(emplaced.Error());
        }

        const uint32 values = lods[lod].sectionLod;
        LodState& state = *emplaced.Value();
        state.generated = lods[lod].generated;
        state.hasSource = lods[lod].hasSource;
        state.hasGeometry = lods[lod].hasGeometry;
        state.showsReduction = lods[lod].showsReduction;
        state.showsBuild = lods[lod].showsBuild;
        state.build = lods[lod].build;
        state.settings = lods[lod].settings;
        state.importRoot = Move(lods[lod].importRoot);
        state.importPath = Move(lods[lod].importPath);
        if (lods[lod].data != nullptr) {
            auto names = GroupNames(lod, *lods[lod].data);
            if (!names) {
                return Result<void>::Failure(names.Error());
            }

            Array<StringView> groups(allocator_);
            for (const String& name : names.Value()->names) {
                if (!groups.TryPushBack(name.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            // 읽지 못한 원본은 이름이 비어 섹션도 비고, 섹션 수는 저장된 묶음 수다.
            if (auto made = ResolveSectionSlots(groups.View(), slotNames.View(), table.View(),
                                                values, lods[lod].map.View(), sections);
                !made) {
                return made;
            }

            state.hasData = true;
            state.readable = names.Value()->readable;
            state.triangles = lods[lod].data->triangleCount;
            out.usageKnown = out.usageKnown && state.readable;
            for (const SectionSlot& section : sections) {
                if (section.slot < slotCount) {
                    out.used[section.slot] = true;
                }
            }

            // 섹션 값이다. 읽지 못한 원본은 이름을 모르므로 빈 이름으로 풀어 명시 번호만 쓴다(묶음
            // 수가 행 상한을 넘으면 손상된 헤더다 — 행을 만들지 않는다, 읽기 실패 Warning은 이미
            // 남았다).
            const uint32 stored = lods[lod].data->polygonGroupCount;
            if (!state.readable && stored <= InspectorMaxCustomRows && !groups.TryResize(stored)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Array<SectionSlot> shown(allocator_);
            if (auto made = ResolveSectionSlots(groups.View(), slotNames.View(), table.View(),
                                                values, lods[lod].map.View(), shown);
                !made) {
                return made;
            }

            if (auto made = ResolveSectionSlots(groups.View(), slotNames.View(), table.View(),
                                                values, Span<const int32>(), defaults);
                !made) {
                return made;
            }

            const auto slotOf = [&state](const SectionSlot& found) noexcept {
                const bool explicitSlot = found.origin == SectionSlotOrigin::Map ||
                                          found.origin == SectionSlotOrigin::Entry;
                return state.readable || explicitSlot ? found.slot : UnknownSlot;
            };
            for (uint32 section = 0; section < shown.Size(); ++section) {
                SectionState value;
                value.slot = slotOf(shown[section]);
                value.defaultSlot = slotOf(defaults[section]);
                if (const SkeletalMeshClothBinding* bound =
                        FindBinding(lods[lod].clothBindings, section)) {
                    value.cloth = bound->dataIndex;
                    value.clothLod = bound->clothLod;
                }

                if (value.slot < sourceSlots.Size()) {
                    value.material = sourceSlots[value.slot].material;
                }

                value.info = ChooseSectionInfo(table.View(), values, section).info;
                if (!state.sections.TryPushBack(value)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        if (resolved != nullptr) {
            Array<SectionSlot> copy(allocator_);
            if (!copy.TryAppend(sections.View()) || !resolved->TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

bool MeshDetailsLayout::Edit(Span<const StringView> fields, StringView title,
                             const MeshVisitor& apply) noexcept {
    return started_ && target_.Edit(fields, title, apply).IsOk();
}

StringView MeshDetailsLayout::Title(StringView skeletal, StringView staticMesh) const noexcept {
    return kind_ == MeshEditorKind::Skeletal ? skeletal : staticMesh;
}

void MeshDetailsLayout::Warn(StringView action, ErrorCode error) const noexcept {
    Log::Warning(LogEditorMesh, "The mesh details could not {Action}: {Error}", action,
                 ErrorCodeName(error));
}

void MeshDetailsLayout::SyncWidgets() noexcept {
    SyncSlots();
    SyncMarks();
    SyncLodSettings();
    SyncHeaders();
    for (uint32 lod = 0; lod < shape_.lods.Size(); ++lod) {
        for (uint32 section = 0; section < shape_.lods[lod].sections.Size(); ++section) {
            SyncSection(lod, section);
        }
    }
}

void MeshDetailsLayout::SyncSlots() noexcept {
    NamePool* pool = started_ ? document_->History().Registry().Names() : nullptr;
    if (pool == nullptr) {
        return;
    }

    Array<Name> names(allocator_);
    auto read = VisitMesh(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                              for (usize index = 0; index < view.slots->Size(); ++index) {
                                  if (!names.TryPushBack((*view.slots)[index].slotName)) {
                                      return Result<bool>::Failure(ErrorCode::OutOfMemory);
                                  }
                              }

                              return Result<bool>::Success(false);
                          }));
    if (!read) {
        Warn("read the material slots", read.Error());
        return;
    }

    for (usize slot = 0; slot < slotWidgets_.Size() && slot < names.Size(); ++slot) {
        SlotWidgets& widgets = slotWidgets_[slot];
        for (WeakPtr<InspectorObjectEntryBox>* weak : {&widgets.material, &widgets.overlay}) {
            if (SharedPtr<InspectorObjectEntryBox> box = weak->Lock()) {
                if (auto refreshed = box->Refresh(); !refreshed) {
                    Warn("refresh a material entry", refreshed.Error());
                }
            }
        }

        if (SharedPtr<ui::Button> remove = widgets.remove.Lock()) {
            remove->SetEnabled(CanDeleteSlot(static_cast<uint32>(slot)));
        }

        // 텍스처 메뉴의 켜짐은 머티리얼이 바뀔 때만 다시 구한다. 여기는 문서 알림 안이라(실행 취소
        // 적용 중일 수 있다) 번역과 패키지 열기는 다음 프레임에 한다(8.7.1절 5).
        const ObjectHandle material = SlotMaterials(static_cast<uint32>(slot)).material;
        if (SharedPtr<ui::ComboButton> textures = widgets.textures.Lock();
            textures && material != widgets.texturesMaterial) {
            widgets.texturesMaterial = material;
            DeferTextures(static_cast<uint32>(slot), textures);
        }

        SharedPtr<ui::EditableTextBox> box = widgets.name.Lock();
        if (!box) {
            continue;
        }

        // None은 빈 글이다(빈 글을 확정하면 None — 8.3절 6 이름 바꾸기).
        const auto textOf = [&](Name name, String& text) noexcept -> Result<void> {
            if (name.IsNone()) {
                return Result<void>::Success();
            }

            auto acquired = pool->Acquire(name);
            return acquired ? text.TryAssign(acquired.Value().View())
                            : Result<void>::Failure(acquired.Error());
        };
        String text(allocator_);
        String shown(allocator_);
        Result<void> got = textOf(names[slot], text);
        if (got) {
            got = textOf(widgets.shownName, shown);
        }

        if (!got) {
            Warn("read a material slot name", got.Error());
            continue;
        }

        // 편집 중인 글자(초점이 있고 마지막으로 맞춘 값과 다르다)는 덮지 않는다. 편집하지 않은
        // 칸은 초점이 있어도 맞춘다 — 옛 글자로 두면 초점을 잃을 때 확정되어 실행 취소를 무른다.
        const StringView current = box->Editor().GetText();
        const bool editing = box->Editor().IsFocused() && current != shown.View();
        widgets.shownName = names[slot];
        if (!editing && current != text.View()) {
            if (auto shown = box->Editor().SetText(text.View()); !shown) {
                Warn("show a material slot name", shown.Error());
            }
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
