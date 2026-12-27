// 절차 메시 컴포넌트에서 정적 메시로 옮길 값을 읽는다(Docs/Design/DynamicMesh 4.7절).
#include "EditorProceduralMeshLog.h"
#include "StaticMeshDraft.h"

#include <Base/Compiler.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshSource/MeshSourceValidation.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor {

namespace {

constexpr uint32 SectionUvChannels = 4;

struct CornerAttributes {
    uint32 normal = 0;
    uint32 tangent = 0;
    uint32 binormalSign = 0;
    uint32 color = 0;
    uint32 texCoord = 0;
    // 다각형 묶음의 것이다.
    uint32 slotName = 0;
};

const Vec2& UvOf(const ProceduralMeshVertex& vertex, uint32 channel) noexcept {
    const Vec2* const uvs[SectionUvChannels] = {&vertex.uv0, &vertex.uv1, &vertex.uv2, &vertex.uv3};
    return *uvs[channel];
}

// 서로 다른 정점 셋을 쓰는 삼각형이다. 메시 원본은 다른 것을 받지 않는다.
bool IsTriangle(Span<const uint32> corners) noexcept {
    return corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0];
}

// 남는 삼각형이 하나라도 있는지다. 두 꼭짓점의 자리가 같은 삼각형은 정적 메시 빌드가 지운다.
bool HasTriangles(const ProceduralMeshSection& section) noexcept {
    for (usize first = 0; first < section.indices.Size(); first += 3) {
        const Vec3& a = section.vertices[section.indices[first]].position;
        const Vec3& b = section.vertices[section.indices[first + 1]].position;
        const Vec3& c = section.vertices[section.indices[first + 2]].position;
        if (a != b && b != c && c != a) {
            return true;
        }
    }

    return false;
}

// 옮길 구간이다. 아니면 null이다.
const ProceduralMeshSection* UsableSection(const ProceduralMeshComponent& component,
                                           usize index) noexcept {
    if (!component.IsSectionUsable(index)) {
        return nullptr;
    }

    const ProceduralMeshSection& section = component.MeshSections()[index];
    return HasTriangles(section) ? &section : nullptr;
}

// 값이 있는데 온전하지 않은 구간의 수다.
uint32 CountBrokenSections(const ProceduralMeshComponent& component) noexcept {
    uint32 broken = 0;
    for (usize index = 0; index < component.MeshSections().Size(); ++index) {
        const ProceduralMeshSection& section = component.MeshSections()[index];
        const bool empty = section.vertices.IsEmpty() && section.indices.IsEmpty();
        broken += !empty && !component.IsSectionUsable(index) ? 1 : 0;
    }

    return broken;
}

// 0이 아닌 값이 있는 마지막 채널까지의 수다. 적어도 하나다.
uint32 CountUvChannels(const ProceduralMeshSection& section, uint32 known) noexcept {
    uint32 count = known;
    for (const ProceduralMeshVertex& vertex : section.vertices) {
        for (uint32 channel = count; channel < SectionUvChannels; ++channel) {
            const Vec2& uv = UvOf(vertex, channel);
            if (uv.x != 0.0f || uv.y != 0.0f) {
                count = channel + 1;
            }
        }
    }

    return count;
}

Result<void> AddAttributes(MeshSource& mesh, uint32 uvChannels, CornerAttributes& out) noexcept {
    struct Request {
        MeshElement element;
        StringView name;
        MeshValueType type;
        uint32 channels;
        uint32& index;
    };

    const Request requests[] = {
        {MeshElement::Corner, MeshAttributeName::Normal, MeshValueType::Vec3, 1, out.normal},
        {MeshElement::Corner, MeshAttributeName::Tangent, MeshValueType::Vec3, 1, out.tangent},
        {MeshElement::Corner, MeshAttributeName::BinormalSign, MeshValueType::Float, 1,
         out.binormalSign},
        {MeshElement::Corner, MeshAttributeName::Color, MeshValueType::Vec4, 1, out.color},
        {MeshElement::Corner, MeshAttributeName::TexCoord, MeshValueType::Vec2, uvChannels,
         out.texCoord},
        {MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1,
         out.slotName},
    };
    for (const Request& request : requests) {
        auto added = mesh.AddAttribute(request.element, request.name, request.type,
                                       static_cast<uint8>(request.channels));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        request.index = added.Value();
    }

    return Result<void>::Success();
}

AssetId MaterialOf(const ProceduralMeshComponent& component, usize section) noexcept {
    const SoftObjectRef<MaterialBase>* material =
        component.OverrideMaterial(static_cast<int32>(section));
    return material != nullptr ? material->asset : AssetId{};
}

// 머티리얼과 충돌 여부가 같은 슬롯의 다각형 묶음이다. 없으면 만든다(DMD24).
Result<uint32> FindOrAddGroup(const ProceduralMeshComponent& component, usize section,
                              bool collision, const CornerAttributes& attributes,
                              StaticMeshDraft& draft) noexcept {
    const AssetId material = MaterialOf(component, section);
    for (usize slot = 0; slot < draft.slots.Size(); ++slot) {
        if (draft.slots[slot].material == material && draft.slots[slot].collision == collision) {
            return Result<uint32>::Success(static_cast<uint32>(slot));
        }
    }

    if (draft.slots.Size() >= StaticMeshMaxMaterialSlots) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    StaticMeshDraftSlot slot;
    slot.material = material;
    slot.section = static_cast<uint32>(section);
    slot.collision = collision;
    if (auto added = draft.slots.TryPushBack(slot); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    auto group = draft.mesh.AddPolygonGroup();
    if (!group) {
        return group;
    }

    auto name = StaticMeshDraftSlotName(draft.mesh.GetAllocator(), slot);
    if (!name) {
        return Result<uint32>::Failure(name.Error());
    }
    if (auto named =
            draft.mesh.SetNameValue(attributes.slotName, 0, group.Value(), name.Value().View());
        !named) {
        return Result<uint32>::Failure(named.Error());
    }

    return group;
}

// 정점마다 원본 정점과 코너를 하나씩 더한다. 번호가 서로 같다.
Result<void> AppendVertices(const ProceduralMeshSection& section,
                            const CornerAttributes& attributes, StaticMeshDraft& draft) noexcept {
    MeshSource& mesh = draft.mesh;
    for (const ProceduralMeshVertex& vertex : section.vertices) {
        auto added = mesh.AddVertex(vertex.position);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto corner = mesh.AddCorner(added.Value());
        if (!corner) {
            return Result<void>::Failure(corner.Error());
        }

        const uint32 at = corner.Value();
        const LinearColor color = LinearColor::FromSRGB(vertex.color);
        mesh.SetVec3(attributes.normal, 0, at, vertex.normal);
        mesh.SetVec3(attributes.tangent, 0, at, vertex.tangent.direction);
        mesh.SetFloat(attributes.binormalSign, 0, at, vertex.tangent.flipBitangent ? -1.0f : 1.0f);
        mesh.SetVec4(attributes.color, 0, at, Vec4(color.r, color.g, color.b, color.a));
        for (uint32 channel = 0; channel < draft.uvChannels; ++channel) {
            mesh.SetVec2(attributes.texCoord, channel, at, UvOf(vertex, channel));
        }
    }

    return Result<void>::Success();
}

uint64 EdgeKey(uint32 a, uint32 b) noexcept {
    const uint64 low = math::Min(a, b);
    const uint64 high = math::Max(a, b);
    return (high << 32) | low;
}

Result<void> AppendTriangles(const ProceduralMeshSection& section, uint32 firstCorner, uint32 group,
                             HashSet<uint64>& edges, MeshSource& mesh) noexcept {
    for (usize first = 0; first < section.indices.Size(); first += 3) {
        const Span<const uint32> source = section.indices.View().Slice(first, 3);
        if (!IsTriangle(source)) {
            continue;
        }

        const uint32 corners[] = {firstCorner + source[0], firstCorner + source[1],
                                  firstCorner + source[2]};
        for (uint32 side = 0; side < 3; ++side) {
            const uint32 from = corners[side];
            const uint32 to = corners[(side + 1) % 3];
            const auto inserted = edges.Add(EdgeKey(from, to));
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }
            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                continue;
            }
            if (auto added = mesh.AddEdge(from, to); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        auto polygon = mesh.AddPolygon(Span<const uint32>(corners), group);
        if (!polygon) {
            return Result<void>::Failure(polygon.Error());
        }
        if (auto added = mesh.AddTriangle(corners[0], corners[1], corners[2], polygon.Value());
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> ReadConvexes(const ProceduralMeshComponent& component,
                          StaticMeshDraft& draft) noexcept {
    uint32 broken = 0;
    const Span<const ProceduralCollisionConvex> convexes = component.CollisionConvexMeshes();
    for (usize index = 0; index < convexes.Size(); ++index) {
        if (!component.IsCollisionConvexUsable(index)) {
            ++broken;
            continue;
        }

        const ProceduralCollisionConvex& convex = convexes[index];
        ConvexGeometry geometry(draft.mesh.GetAllocator());
        if (auto reserved = geometry.vertices.TryReserve(convex.points.Size()); !reserved) {
            return reserved;
        }
        for (const Vec3& point : convex.points) {
            // 자리를 앞에서 잡았으므로 실패하지 않는다.
            (void)geometry.vertices.TryPushBack(Vec3d(point));
        }

        if (auto added = draft.convexes.TryPushBack(Move(geometry)); !added) {
            return added;
        }
    }

    if (broken != 0) {
        Log::Warning(LogEditorProceduralMesh,
                     "{Count} collision convexes of the procedural mesh cannot be used and were "
                     "left out of the static mesh",
                     broken);
    }

    return Result<void>::Success();
}

} // namespace

Result<String> StaticMeshDraftSlotName(Allocator& allocator,
                                       const StaticMeshDraftSlot& slot) noexcept {
    return TryFormat(allocator, "Section{}", slot.section);
}

Result<void> ReadStaticMeshDraft(const ProceduralMeshComponent& component,
                                 StaticMeshDraft& draft) noexcept {
    const usize sectionCount = component.MeshSections().Size();
    const uint32 broken = CountBrokenSections(component);
    uint32 used = 0;
    for (usize index = 0; index < sectionCount; ++index) {
        if (const ProceduralMeshSection* section = UsableSection(component, index);
            section != nullptr) {
            draft.uvChannels = CountUvChannels(*section, draft.uvChannels);
            ++used;
        }
    }

    if (broken != 0) {
        Log::Warning(LogEditorProceduralMesh,
                     "{Count} sections of the procedural mesh have broken vertices or indices and "
                     "were left out of the static mesh",
                     broken);
    }
    if (used == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    CornerAttributes attributes;
    if (auto added = AddAttributes(draft.mesh, draft.uvChannels, attributes); !added) {
        return added;
    }

    HashSet<uint64> edges(draft.mesh.GetAllocator());
    for (usize index = 0; index < sectionCount; ++index) {
        const ProceduralMeshSection* section = UsableSection(component, index);
        if (section == nullptr) {
            continue;
        }

        auto group = FindOrAddGroup(component, index, section->collisionEnabled, attributes, draft);
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        // 구간은 정점을 나눠 쓰지 않는다.
        edges.Clear();
        const uint32 firstCorner = draft.mesh.Count(MeshElement::Corner);
        if (auto added = AppendVertices(*section, attributes, draft); !added) {
            return added;
        }
        if (auto added = AppendTriangles(*section, firstCorner, group.Value(), edges, draft.mesh);
            !added) {
            return added;
        }
    }

    // 유한하지 않은 UV처럼 빌드가 받지 않는 값을 고친다.
    Array<MeshDiagnostic> warnings(draft.mesh.GetAllocator());
    if (auto sanitized = SanitizeMeshSource(draft.mesh, {}, warnings); !sanitized) {
        return sanitized;
    }

    if (!warnings.IsEmpty()) {
        uint64 values = 0;
        for (const MeshDiagnostic& warning : warnings) {
            values += warning.count;
        }

        Log::Warning(LogEditorProceduralMesh,
                     "{Count} vertex values of the procedural mesh are not finite or are out of "
                     "range. Values that are not finite were replaced in the static mesh",
                     values);
    }

    draft.complexAsSimple = component.UsesComplexAsSimpleCollision();
    return ReadConvexes(component, draft);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
