#include "SceneMaterialRecord.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

using material::DynamicMaterialInstance;
using material::MaterialParameterInfo;
using material::MaterialParameterType;

namespace {

constexpr LogCategory LogSceneMaterial{"WorldIntegration.RenderScene"};

// Log에 적을 파라미터 이름이다(키로 넣은 값은 이름이 없다).
StringView DisplayName(const SceneMaterialInstance::Parameter& parameter) noexcept {
    return parameter.name.IsEmpty() ? StringView("(set by key)") : parameter.name.View();
}

} // namespace

SceneMaterialRecord::SceneMaterialRecord(Allocator& allocator,
                                         SharedPtr<SceneMaterialInstance> instance,
                                         SlotHandle slot) noexcept
    : allocator_(allocator), instance_(Move(instance)), slot_(slot), tables_(allocator),
      values_(allocator), parentTextures_(allocator), parentExtents_(allocator), held_(allocator),
      filledParent_(allocator), sentParent_(allocator) {
}

Result<void> SceneMaterialRecord::AddTable(DynamicMaterialInstance&& values) noexcept {
    if (auto added = tables_.TryEmplaceBack(Move(values)); !added) {
        return Result<void>::Failure(added.Error());
    }

    tables_[tables_.Size() - 1].parentVersion = parentVersion_;
    return Result<void>::Success();
}

const DynamicMaterialInstance& SceneMaterialRecord::Layout() const noexcept {
    // 옛 판의 표는 앞에 있고, 지금 판의 표는 prepared_인 동안 하나 이상 있다.
    return tables_[tables_.Size() - 1].values;
}

void SceneMaterialRecord::TrimTables(const render::RenderLane& lane) noexcept {
    for (usize index = tables_.Size(); index-- > 0;) {
        const Table& table = tables_[index];
        const bool unread =
            table.state == TableState::Free || (table.state == TableState::Retiring &&
                                                table.markerSet && lane.IsReached(table.marker));
        if (table.parentVersion != parentVersion_ && unread) {
            (void)tables_.TryRemoveAt(index);
        }
    }
}

void SceneMaterialRecord::NoteParentChanged() noexcept {
    // 아직 준비하지 않았으면 첫 Sync가 새 판을 읽는다.
    if (!prepared_) {
        return;
    }

    parentChanged_ = true;
    replaceNeeded = added;
}

Result<void> SceneMaterialRecord::AdoptParent(const MaterialRenderInfo& parent) noexcept {
    if (prepared_ && !parentChanged_) {
        return Result<void>::Success();
    }

    // 실패하면 prepared_가 거짓으로 남아 다음에 처음부터 다시 한다.
    parentVersion_ += prepared_ ? 1u : 0u;
    prepared_ = false;
    parentChanged_ = false;
    if (auto resolved = Resolve(parent); !resolved) {
        return resolved;
    }

    ResolveAgain(parent);
    return Result<void>::Success();
}

bool SceneMaterialRecord::CanSendOldParent() const noexcept {
    bool sent = false;
    for (const Table& table : tables_) {
        sent =
            sent || (table.state == TableState::Current && table.parentVersion == parentVersion_);
    }

    return added && prepared_ && sent;
}

Result<void> SceneMaterialRecord::Resolve(const MaterialRenderInfo& parent) noexcept {
    const render::RenderMaterialDesc& desc = *parent.desc;
    parentTextures_.Clear();
    parentExtents_.Clear();
    if (auto copied = parentTextures_.TryAppend(desc.textures); !copied) {
        return copied;
    }

    if (auto copied = parentExtents_.TryAppend(desc.textureExtents); !copied) {
        return copied;
    }

    // Texture 파라미터마다 런타임 칸 하나다.
    textureCount_ = desc.referencedTextureCount;
    for (const MaterialParameterInfo& parameter : desc.parameters) {
        textureCount_ += parameter.type == MaterialParameterType::Texture ? 1u : 0u;
    }

    auto made =
        DynamicMaterialInstance::TryCreate(desc.parameters, desc.referencedTextureCount,
                                           desc.referencedSparseVolumeTextureCount, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto counted = made.Value().SetTextureCount(textureCount_); !counted) {
        return counted;
    }

    if (auto added = AddTable(Move(made.Value())); !added) {
        return added;
    }

    prepared_ = true;
    return Result<void>::Success();
}

uint32 SceneMaterialRecord::RuntimeTexture(uint32 slot) const noexcept {
    const DynamicMaterialInstance& table = Layout();
    uint32 reference = table.BaseTextureCount();
    for (uint32 index = 0; index < slot; ++index) {
        reference += table.Parameters()[index].type == MaterialParameterType::Texture ? 1u : 0u;
    }

    return reference;
}

void SceneMaterialRecord::ResolveValue(const MaterialRenderInfo& parent, usize index) noexcept {
    const SceneMaterialInstance::Parameter& parameter = instance_->Parameters()[index];
    Value& value = values_[index];
    value.resolved = true;
    const DynamicMaterialInstance& table = Layout();
    auto slot = Result<uint32>::Failure(ErrorCode::NotFound);
    if (parameter.name.IsEmpty()) {
        slot = table.FindSlot(parameter.key);
    } else if (parent.names != nullptr) {
        // 부모 표의 이름은 부모를 읽은 Registry의 pool에 있다. 새 이름을 만들지 않고 찾기만 한다.
        auto name = parent.names->TryFind(parameter.name.View());
        slot = name ? table.FindSlot(name.Value()) : Result<uint32>::Failure(name.Error());
    }

    if (!slot) {
        Log::Warning(LogSceneMaterial,
                     "Material instance of {Asset} ignores parameter {Name}: the parent has no "
                     "single parameter with that name ({Error})",
                     instance_->Parent(), DisplayName(parameter), ErrorCodeName(slot.Error()));
        return;
    }

    auto type = table.SlotType(slot.Value());
    if (!type || type.Value() != parameter.type) {
        Log::Warning(LogSceneMaterial,
                     "Material instance of {Asset} ignores parameter {Name}: the value type does "
                     "not match the parent parameter",
                     instance_->Parent(), DisplayName(parameter));
        return;
    }

    value.slot = slot.Value();
}

void SceneMaterialRecord::ResolveAgain(const MaterialRenderInfo& parent) noexcept {
    for (usize index = 0; index < values_.Size(); ++index) {
        Value& value = values_[index];
        if (!value.resolved) {
            continue;
        }

        const bool had = value.slot != NoSlot;
        value.slot = NoSlot;
        ResolveValue(parent, index);
        if (value.slot == NoSlot) {
            // 새 판에 없는 파라미터다. 뒤에 다시 생기면 처음 넣은 값처럼 반영한다.
            value.drawn = 0;
            value.waiting = AssetId{};
            value.drawing = AssetId{};
            value.usesRenderTexture = false;
            value.texture = render::RenderTextureRef{};
            value.extent = render::RenderTextureExtent{};
        } else if (!had) {
            value.seen = 0;
            seenRevision_ = 0;
        }
    }
}

Result<void> SceneMaterialRecord::HoldTexture(RenderSceneConnection& connection,
                                              AssetId texture) noexcept {
    for (const AssetId held : held_) {
        if (held == texture) {
            return Result<void>::Success();
        }
    }

    if (auto reserved = held_.TryReserve(held_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto used = connection.UseTexture(texture); !used) {
        return used;
    }

    (void)held_.TryPushBack(texture);
    return Result<void>::Success();
}

void SceneMaterialRecord::TrimTextures(RenderSceneConnection& connection) noexcept {
    usize kept = 0;
    for (usize index = 0; index < held_.Size(); ++index) {
        const AssetId texture = held_[index];
        bool used = false;
        for (const Value& value : values_) {
            used = used || value.waiting == texture || value.drawing == texture ||
                   value.sent == texture;
        }

        if (used) {
            held_[kept++] = texture;
        } else {
            connection.UnuseTexture(texture);
        }
    }

    (void)held_.TryResize(kept);
}

void SceneMaterialRecord::ReleaseTextures(RenderSceneConnection& connection) noexcept {
    for (const AssetId texture : held_) {
        connection.UnuseTexture(texture);
    }

    held_.Clear();
}

bool SceneMaterialRecord::BindTexture(RenderSceneConnection& connection, usize index) noexcept {
    const SceneMaterialInstance::Parameter& parameter = instance_->Parameters()[index];
    Value& value = values_[index];
    value.waiting = AssetId{};
    if (!parameter.usesRenderTexture && !parameter.texture.IsNull()) {
        // 준비될 때까지 앞 값을 그린다.
        if (auto held = HoldTexture(connection, parameter.texture); !held) {
            if (value.reported != parameter.revision) {
                value.reported = parameter.revision;
                Log::Warning(LogSceneMaterial,
                             "Material instance of {Asset} cannot show the new texture of "
                             "parameter {Name} yet: texture {Texture} could not be requested "
                             "({Error}); it is retried every frame",
                             instance_->Parent(), DisplayName(parameter), parameter.texture,
                             ErrorCodeName(held.Error()));
            }

            return false;
        }

        value.waiting = parameter.texture;
        return true;
    }

    value.drawn = parameter.revision;
    value.drawing = AssetId{};
    value.usesRenderTexture = parameter.usesRenderTexture;
    value.texture = parameter.renderTexture;
    value.extent = parameter.renderTextureExtent;
    dirty_ = true;
    return true;
}

void SceneMaterialRecord::DropReplacedRenderTextures() noexcept {
    const Span<const SceneMaterialInstance::Parameter> parameters = instance_->Parameters();
    for (Value& value : values_) {
        if (!value.usesRenderTexture) {
            continue;
        }

        // 이름과 키로 모두 넣을 수 있으므로 같은 자리의 값을 모두 본다.
        bool replaced = false;
        for (usize index = 0; index < values_.Size(); ++index) {
            replaced = replaced || (values_[index].slot == value.slot &&
                                    parameters[index].revision > value.drawn);
        }

        if (replaced) {
            value.drawn = 0;
            value.usesRenderTexture = false;
            value.texture = render::RenderTextureRef{};
            value.extent = render::RenderTextureExtent{};
            dirty_ = true;
        }
    }
}

void SceneMaterialRecord::NoteTexturesChanged(const RenderSceneConnection& connection,
                                              Span<const AssetId> changed) noexcept {
    for (const AssetId texture : changed) {
        for (Value& value : values_) {
            if (value.drawing == texture) {
                ReadTexture(connection, texture, value);
            }

            // 새 값을 아직 보내지 않았으면 렌더러는 앞 값의 텍스처를 쓴다.
            if (value.drawing == texture || value.sent == texture) {
                replaceNeeded = added;
                dirty_ = true;
            }
        }
    }
}

void SceneMaterialRecord::ReadTexture(const RenderSceneConnection& connection, AssetId texture,
                                      Value& value) noexcept {
    // 실패한 텍스처는 null이고 까닭은 텍스처 캐시가 남긴다. 장치 생성에 실패한 handle을 묶으면
    // 머티리얼 전체가 기본 머티리얼로 바뀌므로 Ready인 것만 묶는다.
    value.texture = render::RenderTextureRef{};
    value.extent = render::RenderTextureExtent{};
    TextureRenderInfo info;
    if (connection.FindTexture(texture, info) && info.state == TextureRenderState::Ready) {
        const bool volume = info.dimension == graphics::TextureDimension::Texture3D;
        const bool array = info.dimension == graphics::TextureDimension::Texture2DArray;
        value.texture = render::RenderTextureRef{info.handle.slot};
        value.extent = {info.width, info.height, volume ? info.depth : array ? info.slices : 1u};
    }
}

void SceneMaterialRecord::PollTexture(RenderSceneConnection& connection, Value& value) noexcept {
    TextureRenderInfo info;
    const bool known = connection.FindTexture(value.waiting, info);
    if (known && (info.state == TextureRenderState::Loading ||
                  info.state == TextureRenderState::Uploading)) {
        return;
    }

    value.drawn = value.seen;
    value.drawing = value.waiting;
    value.usesRenderTexture = false;
    value.waiting = AssetId{};
    ReadTexture(connection, value.drawing, value);
    dirty_ = true;
}

Result<void> SceneMaterialRecord::Sync(RenderSceneConnection& connection,
                                       const MaterialRenderInfo& parent) noexcept {
    const Span<const SceneMaterialInstance::Parameter> parameters = instance_->Parameters();
    if (seenRevision_ != instance_->Revision()) {
        if (auto sized = values_.TryResize(parameters.Size()); !sized) {
            return sized;
        }

        bool settled = true;
        for (usize index = 0; index < parameters.Size(); ++index) {
            Value& value = values_[index];
            if (value.seen == parameters[index].revision) {
                continue;
            }

            if (!value.resolved) {
                ResolveValue(parent, index);
            }

            const uint64 revision = parameters[index].revision;
            if (value.slot != NoSlot) {
                if (parameters[index].type != MaterialParameterType::Texture) {
                    value.drawn = revision;
                    dirty_ = true;
                } else if (!BindTexture(connection, index)) {
                    settled = false;
                    continue;
                }
            }

            value.seen = revision;
        }

        DropReplacedRenderTextures();
        if (settled) {
            seenRevision_ = instance_->Revision();
        }
    }

    for (Value& value : values_) {
        if (!value.waiting.IsNull()) {
            PollTexture(connection, value);
        }
    }

    TrimTextures(connection);
    return Result<void>::Success();
}

bool SceneMaterialRecord::IsDrawn(usize index) const noexcept {
    const Value& value = values_[index];
    if (value.slot == NoSlot || value.drawn == 0) {
        return false;
    }

    for (const Value& other : values_) {
        if (other.slot == value.slot && other.drawn > value.drawn) {
            return false;
        }
    }

    return true;
}

void SceneMaterialRecord::Apply(DynamicMaterialInstance& table) const noexcept {
    // 자리와 종류는 ResolveValue가 확인했다 — 설정은 실패하지 않는다.
    const Span<const SceneMaterialInstance::Parameter> parameters = instance_->Parameters();
    // 다시 쓰는 표에는 지금은 그리지 않는 렌더 텍스처의 칸 번호가 남아 있을 수 있다.
    for (usize index = 0; index < values_.Size(); ++index) {
        const uint32 slot = values_[index].slot;
        if (slot != NoSlot && parameters[index].type == MaterialParameterType::Texture) {
            (void)table.SetTexture(slot, table.ParentTexture(slot).Value());
        }
    }

    for (usize index = 0; index < values_.Size(); ++index) {
        const Value& value = values_[index];
        if (!IsDrawn(index)) {
            continue;
        }

        const double (&values)[material::MaterialParameterComponents] = parameters[index].values;
        switch (parameters[index].type) {
        case MaterialParameterType::Scalar:
            (void)table.SetScalar(value.slot, static_cast<float>(values[0]));
            break;
        case MaterialParameterType::Vector:
            (void)table.SetVector(value.slot, LinearColor(static_cast<float>(values[0]),
                                                          static_cast<float>(values[1]),
                                                          static_cast<float>(values[2]),
                                                          static_cast<float>(values[3])));
            break;
        case MaterialParameterType::DoubleVector:
            (void)table.SetDoubleVector(value.slot, values);
            break;
        case MaterialParameterType::DynamicBool:
            (void)table.SetBool(value.slot, values[0] != 0.0);
            break;
        case MaterialParameterType::Texture:
            (void)table.SetTexture(value.slot, RuntimeTexture(value.slot));
            break;
        default:
            break;
        }
    }
}

Result<void> SceneMaterialRecord::WriteTable(const render::RenderLane& lane) noexcept {
    TrimTables(lane);
    usize free = NoTable;
    for (usize index = 0; index < tables_.Size() && free == NoTable; ++index) {
        const Table& table = tables_[index];
        const bool reached =
            table.state == TableState::Retiring && table.markerSet && lane.IsReached(table.marker);
        const bool current = table.parentVersion == parentVersion_;
        free = current && (table.state == TableState::Free || reached) ? index : NoTable;
    }

    if (free == NoTable) {
        // 부모의 새 판이 이미 보일 수 있으므로 부모 표가 아니라 가진 표에서 만든다.
        auto made = Layout().TryClone(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = AddTable(Move(made.Value())); !added) {
            return added;
        }

        free = tables_.Size() - 1;
    }

    Table& table = tables_[free];
    Apply(table.values);
    table.state = TableState::InFlight;
    table.markerSet = false;
    inFlightTable_ = free;
    return Result<void>::Success();
}

Result<void> SceneMaterialRecord::FillDesc(FrameArena& arena,
                                           render::RenderMaterialDesc& desc) const noexcept {
    auto textures = arena.TryNewArray<render::RenderTextureRef>(textureCount_);
    auto extents = arena.TryNewArray<render::RenderTextureExtent>(textureCount_);
    if (!textures || !extents) {
        return Result<void>::Failure(!textures ? textures.Error() : extents.Error());
    }

    // 쓰지 않는 런타임 칸은 null이다(어느 파라미터도 가리키지 않는다).
    for (usize index = 0; index < textureCount_; ++index) {
        const bool own = index < parentTextures_.Size();
        textures.Value()[index] = own ? parentTextures_[index] : render::RenderTextureRef{};
        extents.Value()[index] = own ? parentExtents_[index] : render::RenderTextureExtent{};
    }

    const Span<const SceneMaterialInstance::Parameter> parameters = instance_->Parameters();
    for (usize index = 0; index < values_.Size(); ++index) {
        const Value& value = values_[index];
        if (parameters[index].type != MaterialParameterType::Texture || !IsDrawn(index)) {
            continue;
        }

        const uint32 reference = RuntimeTexture(value.slot);
        textures.Value()[reference] = value.texture;
        extents.Value()[reference] = value.extent;
    }

    desc.parameters = tables_[inFlightTable_].values.Parameters();
    desc.textures = Span<const render::RenderTextureRef>(textures.Value().Data(), textureCount_);
    desc.textureExtents =
        Span<const render::RenderTextureExtent>(extents.Value().Data(), textureCount_);
    desc.referencedTextureCount = textureCount_;
    return Result<void>::Success();
}

Result<void> SceneMaterialRecord::KeepParent(const render::RenderMaterialDesc& desc) noexcept {
    return filledParent_.Assign(desc);
}

bool SceneMaterialRecord::Commit(RenderSceneConnection& connection, bool accepted) noexcept {
    const usize written = inFlightTable_;
    inFlightTable_ = NoTable;
    const bool replaced = accepted && replaceInFlight;
    addInFlight = false;
    replaceInFlight = false;
    updateInFlight = false;
    if (written != NoTable && !accepted) {
        // 렌더러가 받지 않은 표는 아무도 읽지 않는다. dirty_가 남아 다음 packet에 다시 싣는다.
        tables_[written].state = TableState::Free;
    } else if (written != NoTable) {
        for (Table& table : tables_) {
            if (table.state == TableState::Current) {
                table.state = TableState::Retiring;
                table.markerSet = false;
            }
        }

        tables_[written].state = TableState::Current;
        added = true;
        replaceNeeded = replaceNeeded && !replaced;
        dirty_ = false;
        // 앞 것의 배열은 다음에 다시 쓴다.
        SceneMaterialParent previous = Move(sentParent_);
        sentParent_ = Move(filledParent_);
        filledParent_ = Move(previous);
        for (Value& value : values_) {
            value.sent = value.drawing;
        }

        TrimTextures(connection);
    }

    for (const Table& table : tables_) {
        if (table.state == TableState::Retiring && !table.markerSet) {
            return true;
        }
    }

    return false;
}

void SceneMaterialRecord::AttachMarker(const render::LaneMarker* marker) noexcept {
    for (Table& table : tables_) {
        if (table.state != TableState::Retiring || table.markerSet) {
            continue;
        }

        if (marker == nullptr) {
            table.state = TableState::Free;
            continue;
        }

        table.marker = *marker;
        table.markerSet = true;
    }
}

} // namespace rocks
