#include <ShaderCompiler/MaterialShaderStatistics.h>

#include "ShaderLibraryJobs.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <ShaderCompiler/ShaderNugget.h>
#include <ShaderCore/ShaderLibrary.h>

// 머티리얼 대표 셰이더의 명령 수(Docs/Design/ShaderSystem 16.3절 SSD104)다. 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::shader {

namespace {

// bundle이 쓰는 정점 입력을 등록부에서 찾아 id 차례로 담는다(열거가 그 차례를 받는다).
Result<void> CollectStatisticsInputs(const ShaderTypeRegistry& registry,
                                     Span<const VertexInputTypeId> ids,
                                     Array<ShaderVertexInputType>& out) noexcept {
    for (const VertexInputTypeId id : ids) {
        const ShaderVertexInputType* input =
            id == NoVertexInputType ? nullptr : registry.FindVertexInputType(id);
        if (input == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = out.TryPushBack(*input); !added) {
            return added;
        }
    }

    algo::Sort(out.View(),
               [](const ShaderVertexInputType& left, const ShaderVertexInputType& right) noexcept {
                   return left.id < right.id;
               });
    return Result<void>::Success();
}

Result<void> ReadStatisticsResult(const ShaderCompileJobResult& compiled, uint64 type,
                                  MaterialShaderSlotResult& out) noexcept {
    out.type = type;
    if (auto copied = out.diagnostics.TryAssign(compiled.diagnostics.View()); !copied) {
        return copied;
    }

    switch (compiled.status) {
    case ShaderCompileStatus::Success:
        break;
    case ShaderCompileStatus::UnsupportedCapability:
        out.status = MaterialShaderSlotStatus::Unsupported;
        return Result<void>::Success();
    case ShaderCompileStatus::Cancelled:
        return Result<void>::Failure(ErrorCode::Cancelled);
    case ShaderCompileStatus::PreprocessError:
    case ShaderCompileStatus::CompileError:
        out.status = MaterialShaderSlotStatus::Failed;
        return Result<void>::Success();
    case ShaderCompileStatus::InvalidJob:
    case ShaderCompileStatus::ToolError:
    case ShaderCompileStatus::WorkerFailed:
    case ShaderCompileStatus::CacheFailed:
        out.status = MaterialShaderSlotStatus::NotCompiled;
        return Result<void>::Success();
    }

    auto statistics =
        DecodeShaderStatistics(compiled.values.Part(ShaderNuggetValue::Statistics).View());
    if (!statistics) {
        return Result<void>::Failure(statistics.Error());
    }

    out.status = MaterialShaderSlotStatus::Counted;
    out.statistics = statistics.Value();
    return Result<void>::Success();
}

// 컴파일할 수 없는 형식의 답이다.
Result<void> ReportUnsupportedSlots(Allocator& allocator, usize count,
                                    MaterialShaderStatisticsReport& out) noexcept {
    for (usize index = 0; index < count; ++index) {
        auto slot = out.slots.TryEmplaceBack(allocator);
        if (!slot) {
            out.slots.Clear();
            return Result<void>::Failure(slot.Error());
        }

        slot.Value()->status = MaterialShaderSlotStatus::Unsupported;
    }

    return Result<void>::Success();
}

} // namespace

usize FindMaterialShaderSlot(Span<const ShaderLibraryCombination> plans,
                             const MaterialShaderSlot& slot) noexcept {
    for (const uint64 type : slot.types) {
        if (type == 0) {
            break;
        }

        for (usize index = 0; index < plans.Size(); ++index) {
            const ShaderLibraryCombination& plan = plans[index];
            const bool isInput = plan.vertexInputType == NoVertexInputType ||
                                 plan.vertexInputType == slot.vertexInputType;
            if (plan.type->nameHash == type && isInput) {
                return index;
            }
        }
    }

    return IndexNone;
}

Result<void> CompileMaterialShaderStatistics(const MaterialShaderStatisticsDesc& desc,
                                             MaterialShaderStatisticsReport& out) noexcept {
    out.shaderCount = 0;
    out.slots.Clear();
    if (desc.allocator == nullptr || desc.registry == nullptr || desc.manager == nullptr ||
        desc.format == nullptr || desc.bundle.materialSource.IsEmpty() ||
        !(desc.bundle.formatId == desc.format->definition.Id())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!desc.registry->IsFrozen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = *desc.allocator;
    if (desc.format->definition.state != ShaderFormatState::Supported) {
        return ReportUnsupportedSlots(allocator, desc.slots.Size(), out);
    }

    Array<ShaderVertexInputType> inputs(allocator);
    if (auto collected =
            CollectStatisticsInputs(*desc.registry, desc.bundle.vertexInputTypes, inputs);
        !collected) {
        return collected;
    }

    Array<ShaderLibraryCombination> plans(allocator);
    if (auto enumerated = EnumerateMaterialShaderCombinations(
            desc.registry->Types(), inputs.View(), MakeShaderFormatFacts(desc.format->definition),
            desc.bundle.traits, MaterialShaderBundleId(desc.bundle.shaderSetId), false, plans);
        !enumerated) {
        return enumerated;
    }

    // 칸마다 job 번호다. 저장소는 예약한 뒤 옮기지 않는다.
    Array<usize> slotJobs(allocator);
    Array<usize> jobPlans(allocator);
    Array<ShaderLibraryJobStorage> storage(allocator);
    Array<ShaderCompileJob> jobs(allocator);
    const usize slotCount = desc.slots.Size();
    if (!slotJobs.TryReserve(slotCount) || !jobPlans.TryReserve(slotCount) ||
        !storage.TryReserve(slotCount) || !jobs.TryReserve(slotCount) ||
        !out.slots.TryReserve(slotCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const MaterialShaderSlot& slot : desc.slots) {
        const usize plan = FindMaterialShaderSlot(plans.View(), slot);
        usize job = IndexNone;
        for (usize index = 0; plan != IndexNone && job == IndexNone && index < jobPlans.Size();
             ++index) {
            job = jobPlans[index] == plan ? index : IndexNone;
        }

        if (plan != IndexNone && job == IndexNone) {
            (void)storage.TryPushBack(ShaderLibraryJobStorage{});
            auto made =
                MakeShaderLibraryJob(plans[plan], *desc.format, *desc.registry,
                                     desc.bundle.materialSource, storage[storage.Size() - 1]);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value().statistics = true;
            job = jobs.Size();
            (void)jobs.TryPushBack(made.Value());
            (void)jobPlans.TryPushBack(plan);
        }

        (void)slotJobs.TryPushBack(job);
    }

    Array<ShaderCompileJobResult> compiled(allocator);
    if (!jobs.IsEmpty()) {
        if (auto finished = desc.manager->Compile(jobs.View(), compiled, desc.control); !finished) {
            return finished;
        }
    }

    for (const usize job : slotJobs) {
        MaterialShaderSlotResult result(allocator);
        if (job != IndexNone) {
            const uint64 type = plans[jobPlans[job]].type->nameHash;
            if (auto read = ReadStatisticsResult(compiled[job], type, result); !read) {
                out.slots.Clear();
                return read;
            }
        }

        (void)out.slots.TryPushBack(Move(result));
    }

    out.shaderCount = static_cast<uint32>(plans.Size());

    return Result<void>::Success();
}

} // namespace rocks::shader
