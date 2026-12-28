#include "StaticMeshPortMeshFill.h"

#include "EnginePlumeLog.h"
#include "StaticMeshPortInstanceData.h"
#include "StaticMeshPortSocketText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/StaticMesh/StaticMesh.h>

// StaticMesh 포트가 연 메시에서 섹션·소켓·bounds 칸을 채운다(Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 초기화 4–7 — UE Init 870–1050).
namespace rocks {

namespace {

// UE 소켓 목록은 uint16이다(UE와 같은 상한 — 넘으면 초기화 실패).
constexpr usize MaxSockets = 65535;

} // namespace

// 섹션 필터 목록·섹션 정보·면적 가중 표다(9.20.5절 초기화 4·5 — UE 870–930).
Result<void> StaticMeshPortFillSections(StaticMeshPortInstanceData& state,
                                        const StaticMeshRenderLod& lod,
                                        Span<const int32> allowedSlots,
                                        Allocator& allocator) noexcept {
    const Span<const MeshRenderSection> sections = lod.sections.View();
    auto allowed = [allowedSlots](uint32 slot) noexcept {
        if (allowedSlots.IsEmpty()) {
            return true;
        }

        for (const int32 value : allowedSlots) {
            if (value >= 0 && static_cast<uint32>(value) == slot) {
                return true;
            }
        }

        return false;
    };

    // 걸러진 섹션을 앞에, 나머지를 뒤에 둔다(무리 안 차례는 섹션 차례 — UE Insert·Add와 같다).
    for (int32 pass = 0; pass < 2; ++pass) {
        const bool filteredPass = pass == 0;
        for (usize index = 0; index < sections.Size(); ++index) {
            const MeshRenderSection& section = sections[index];
            if (section.triangleCount == 0 || allowed(section.materialIndex) != filteredPass) {
                continue;
            }

            if (auto pushed =
                    state.filteredAndUnfilteredSections.TryPushBack(static_cast<int32>(index));
                !pushed) {
                return pushed;
            }

            const int32 triangles = static_cast<int32>(section.triangleCount);
            if (filteredPass) {
                ++state.filteredSectionCount;
                state.filteredTriangleCount += triangles;
            } else {
                state.unfilteredTriangleCount += triangles;
            }
        }
    }

    const StaticMeshAreaSampling& sampling = lod.areaWeightedSampling;
    state.areaWeighted =
        sampling.HasTables() && sampling.sectionTriangles.Size() == sections.Size();
    const usize listed = state.filteredAndUnfilteredSections.Size();
    if (auto resized = state.sectionInfos.TryResize(listed); !resized) {
        return resized;
    }

    for (usize index = 0; index < listed; ++index) {
        const MeshRenderSection& section =
            sections[static_cast<usize>(state.filteredAndUnfilteredSections[index])];
        StaticMeshPortSectionInfo& info = state.sectionInfos[index];
        info.firstTriangle = static_cast<int32>(section.firstIndex / 3);
        info.triangleCount = static_cast<int32>(section.triangleCount);
    }

    // 무리마다 섹션 alias 표다. 면적 가중이 아니면 확률 1·자기 차례다.
    const usize groups[2][2] = {{0, static_cast<usize>(state.filteredSectionCount)},
                                {static_cast<usize>(state.filteredSectionCount), listed}};
    for (const auto& group : groups) {
        const usize begin = group[0];
        const usize end = group[1];
        if (!state.areaWeighted) {
            for (usize index = begin; index < end; ++index) {
                state.sectionInfos[index].probability = 1.0f;
                state.sectionInfos[index].alias = static_cast<int32>(index - begin);
            }

            continue;
        }

        Array<float> weights(allocator);
        if (auto resized = weights.TryResize(end - begin); !resized) {
            return resized;
        }

        for (usize index = begin; index < end; ++index) {
            const usize section = static_cast<usize>(state.filteredAndUnfilteredSections[index]);
            weights[index - begin] = sampling.sectionTriangles[section].totalWeight;
        }

        math::WeightedAliasTable table(allocator);
        if (auto built = table.Build(weights.View()); !built) {
            return built;
        }

        for (usize index = begin; index < end; ++index) {
            state.sectionInfos[index].probability = table.Probabilities()[index - begin];
            state.sectionInfos[index].alias = table.Aliases()[index - begin];
        }
    }

    return Result<void>::Success();
}

// 소켓 값과 필터 목록이다(9.20.5절 초기화 6 — UE 1006–1050).
Result<void> StaticMeshPortFillSockets(StaticMeshPortInstanceData& state, const StaticMesh& mesh,
                                       NamePool* meshNames, Span<const String> filters,
                                       const StaticMeshPortSocketText& text) noexcept {
    const usize count = mesh.sockets.Size();
    if (count > MaxSockets) {
        Log::Warning(LogEnginePlume,
                     "Plume StaticMeshPort '{Port}' requires more sockets '{Count}' than we "
                     "currently support '{Max}' Mesh '{Mesh}' Component '{Slot}:{Generation}'",
                     text.port, count, MaxSockets, text.mesh, text.component.slot,
                     text.component.generation);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto resized = state.sockets.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        const MeshSocket& socket = mesh.sockets[index];
        StaticMeshPortSocket& out = state.sockets[index];
        out.location = Vec3(socket.relativeLocation);
        out.rotation = Quat(socket.relativeRotation.ToQuaternion());
        out.scale = Vec3(socket.relativeScale);
    }

    if (filters.IsEmpty()) {
        // 필터가 없으면 목록은 모든 소켓이고 걸러진 수는 0이다(UE는 목록을 만들지 않는다 — 고침,
        // PUD349).
        for (usize index = 0; index < count; ++index) {
            if (auto pushed =
                    state.filteredAndUnfilteredSockets.TryPushBack(static_cast<uint16>(index));
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 소켓 이름은 메시 Registry 이름표에 있다. 필터 글과 ASCII 대소문자 무시로 비교한다(UE FName).
    auto socketNamed = [&](StringView filter) noexcept -> int32 {
        if (meshNames == nullptr) {
            return -1;
        }

        for (usize index = 0; index < count; ++index) {
            auto lease = meshNames->Acquire(mesh.sockets[index].name);
            if (lease && EqualsIgnoringAsciiCase(lease.Value().View(), filter)) {
                return static_cast<int32>(index);
            }
        }

        return -1;
    };

    for (const String& filter : filters) {
        const int32 found = socketNamed(filter.View());
        if (found < 0) {
            Log::Warning(LogEnginePlume,
                         "Plume StaticMeshPort '{Port}' could not find socket '{Name}' Mesh "
                         "'{Mesh}' Component '{Slot}:{Generation}'",
                         text.port, filter.View(), text.mesh, text.component.slot,
                         text.component.generation);
            continue;
        }

        if (auto pushed =
                state.filteredAndUnfilteredSockets.TryPushBack(static_cast<uint16>(found));
            !pushed) {
            return pushed;
        }
    }

    state.filteredSocketCount = static_cast<int32>(state.filteredAndUnfilteredSockets.Size());
    // 걸러지지 않은 소켓을 뒤에 더한다(이미 있으면 빼고 — UE AddUnique).
    for (usize index = 0; index < count; ++index) {
        bool listed = false;
        for (const uint16 value : state.filteredAndUnfilteredSockets) {
            listed = listed || value == static_cast<uint16>(index);
        }

        if (listed) {
            continue;
        }

        if (auto pushed =
                state.filteredAndUnfilteredSockets.TryPushBack(static_cast<uint16>(index));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 메시 확장 bounds의 중심·반 크기다(UE GetExtendedBounds — StaticMesh.cpp 5107).
void StaticMeshPortFillBounds(StaticMeshPortInstanceData& state, const StaticMesh& mesh) noexcept {
    const Vec3d minimum = mesh.renderData.box.min - mesh.negativeBoundsExtension;
    const Vec3d maximum = mesh.renderData.box.max + mesh.positiveBoundsExtension;
    const Vec3d center = (minimum + maximum) * 0.5;
    const Vec3d half = (maximum - minimum) * 0.5;
    state.boundsCenter = Vec3(center);
    state.boundsHalfExtent = Vec3(half);
}

} // namespace rocks
