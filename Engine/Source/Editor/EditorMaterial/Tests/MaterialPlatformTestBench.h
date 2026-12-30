#pragma once

#include "../Private/PlatformStats/MaterialPlatformChoice.h"
#include "../Private/PlatformStats/MaterialPlatformColumn.h"
#include "../Private/PlatformStats/MaterialPlatformShaders.h"
#include "../Private/PlatformStats/MaterialPlatformStats.h"
#include "../Private/PlatformStats/MaterialPlatforms.h"
#include "MaterialDiagnosisTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <Localization/TextContext.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <string.h>

// Platform Stats 시험의 형식 목록과 결과다(Docs/Design/MaterialEditor 14.6절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_platform_test {

using namespace material_diagnosis_test;
using editor::MaterialPlatform;
using editor::MaterialPlatformCategory;
using editor::MaterialPlatformChoice;
using editor::MaterialPlatformColumn;
using editor::MaterialPlatforms;
using editor::MaterialPlatformShader;
using editor::MaterialPlatformStage;
using editor::MaterialPlatformStats;
using material::MaterialQualityLevel;

inline constexpr StringView PlatformD3D11 = "D3D11_SM5";
inline constexpr StringView PlatformD3D12 = "D3D12_SM6";
inline constexpr StringView PlatformVulkan = "VULKAN_SM5";
inline constexpr StringView PlatformGles = "GLES31_PC";
inline constexpr StringView PlatformIos = "METAL_IOS";
inline constexpr StringView PlatformConsole = "MY_CONSOLE";
inline constexpr uint32 PlatformRenderPaths = shader::ShaderRenderPathDeferred;

// 글을 화면에 보이는 대로 푼다. 빈 글이거나 실패하면 비었다.
inline String ShownText(Allocator& allocator, const Text& text) noexcept {
    String shown(allocator);
    if (text.IsEmpty()) {
        return shown;
    }

    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    CHECK(resolved && shown.TryAssign(resolved.Value().value.View()));
    return shown;
}

// 형식 여섯이다. METAL_IOS와 콘솔은 만들 수 없고 렌더러는 D3D12다.
inline SharedPtr<const MaterialPlatforms> MakeTestPlatforms(Allocator& allocator) noexcept {
    struct Format {
        StringView id;
        shader::ShaderBackend backend;
        uint32 classes;
        bool canCompile;
    };

    // 차례는 표의 차례와 일부러 다르다.
    constexpr Format Formats[] = {
        {PlatformConsole, shader::ShaderBackend::D3D12, shader::ShaderPlatformClassConsole, false},
        {PlatformIos, shader::ShaderBackend::Metal, shader::ShaderPlatformClassMobile, false},
        {PlatformGles, shader::ShaderBackend::OpenGL,
         shader::ShaderPlatformClassMobile | shader::ShaderPlatformClassPc, true},
        {PlatformVulkan, shader::ShaderBackend::Vulkan, shader::ShaderPlatformClassPc, true},
        {PlatformD3D12, shader::ShaderBackend::D3D12, shader::ShaderPlatformClassPc, true},
        {PlatformD3D11, shader::ShaderBackend::D3D11, shader::ShaderPlatformClassPc, true},
    };
    Array<shader::ShaderFormatFacts> facts(allocator);
    Array<String> compilable(allocator);
    for (const Format& format : Formats) {
        shader::ShaderFormatFacts item;
        String id(allocator);
        if (!shader::SetShaderFormatFactsId(item, format.id) || !id.TryAssign(format.id)) {
            return nullptr;
        }

        item.backend = format.backend;
        item.platformClasses = format.classes;
        if (!facts.TryPushBack(item) || (format.canCompile && !compilable.TryPushBack(Move(id)))) {
            return nullptr;
        }
    }

    const ShaderSettings settings;
    auto made = editor::MakeMaterialPlatforms(allocator, {.formats = facts.View(),
                                                          .compilable = compilable.View(),
                                                          .drawnFormat = PlatformD3D12,
                                                          .shaderSettings = &settings,
                                                          .renderPaths = PlatformRenderPaths});
    return made ? Move(made.Value()) : nullptr;
}

inline const MaterialPlatform* FindTestPlatform(const MaterialPlatforms& platforms,
                                                StringView id) noexcept {
    for (const MaterialPlatform& platform : platforms.items) {
        if (platform.facts.FormatId() == id) {
            return &platform;
        }
    }

    return nullptr;
}

// 물음의 모든 칸을 status로 답한다. 실패하면 null이다.
inline SharedPtr<const shader::ShaderStatisticsAnswer>
MakeTestAnswer(Allocator& allocator, usize slots, const shader::ShaderStatistics& statistics,
               shader::MaterialShaderSlotStatus status = shader::MaterialShaderSlotStatus::Counted,
               StringView diagnostics = {}) noexcept {
    auto answer = SharedPtr<shader::ShaderStatisticsAnswer>::TryMake(allocator, allocator);
    if (!answer) {
        return nullptr;
    }

    answer.Value()->report.shaderCount = 40;
    for (usize slot = 0; slot < slots; ++slot) {
        shader::MaterialShaderSlotResult result(allocator);
        result.status = status;
        result.statistics = statistics;
        if (!result.diagnostics.TryAssign(diagnostics) ||
            !answer.Value()->report.slots.TryPushBack(Move(result))) {
            return nullptr;
        }
    }

    return SharedPtr<const shader::ShaderStatisticsAnswer>(Move(answer.Value()));
}

// 머티리얼 하나와 그 결과 모델이다.
struct PlatformStatsBench {
    PlatformStatsBench() noexcept
        : choice(diagnosed.nodes.env.allocator), table(diagnosed.nodes.env.allocator) {
        Allocator& allocator = diagnosed.nodes.env.allocator;
        platforms = MakeTestPlatforms(allocator);
        if (!diagnosed.ok || !platforms) {
            return;
        }

        table.SetServed(true);
        auto made = UniquePtr<MaterialPlatformStats>::TryMake(
            allocator, allocator,
            MaterialPlatformStats::Sources{
                .translation = {.packages = *diagnosed.nodes.set,
                                .index = diagnosed.nodes.project.index,
                                .catalog = diagnosed.nodes.catalog,
                                .material = diagnosed.material,
                                .platforms = platforms,
                                .titles = diagnosed.titles.Get()},
                .choice = choice,
                .table = table,
                .readName = Delegate<Result<void>(String&)>::CreateLambda(
                    [](String& out) noexcept { return out.TryAssign("M_Diagnosed"); }),
                .listDerived =
                    Delegate<Result<void>(Array<editor::MaterialPlatformSubject>&)>::CreateRaw(
                        this, &PlatformStatsBench::ListDerived)});
        if (made) {
            stats = Move(made.Value());
            ok = true;
        }
    }

    ~PlatformStatsBench() {
        stats.Reset();
    }

    // derived를 "MI_0"부터 이름 붙여 준다.
    Result<void> ListDerived(Array<editor::MaterialPlatformSubject>& out) noexcept {
        for (usize index = 0; index < derived.Size(); ++index) {
            editor::MaterialPlatformSubject subject(out.GetAllocator());
            subject.asset = derived[index];
            StringBuilder<> name(out.GetAllocator());
            if (!name.TryAppendFormat("MI_{}", index) || !subject.name.TryAssign(name.View()) ||
                !out.TryPushBack(Move(subject))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    void Update(bool isShown = true, bool canRead = true) noexcept {
        stats->Update(revision, document, canRead, isShown, now);
    }

    // 답을 기다리는 일만 남을 때까지 갱신한다.
    bool Settle() noexcept {
        constexpr usize MaximumFrames = 32;
        for (usize frame = 0; frame < MaximumFrames; ++frame) {
            if (!stats->NeedsFrames(revision, document, true, true, now)) {
                return true;
            }

            Update();
        }

        return false;
    }

    bool IsWorking() const noexcept {
        return stats->IsWorking(revision);
    }

    // 고친 그래프를 다시 읽게 한다.
    void NoteEdit() noexcept {
        ++revision;
        ++document;
        now += MaterialPlatformStats::RestartIntervalNanoseconds;
    }

    // 기다리는 물음에 모두 답한다. 답한 수를 돌려준다.
    usize
    AnswerAll(uint32 instructions,
              shader::MaterialShaderSlotStatus status = shader::MaterialShaderSlotStatus::Counted,
              StringView diagnostics = {}) noexcept {
        usize answered = 0;
        while (const Optional<shader::ShaderStatisticsTicket> ticket = table.Next()) {
            const shader::ShaderStatistics statistics{
                .source = shader::ShaderStatisticsSource::Dxbc, .instructions = instructions};
            if (!table.Complete(*ticket, MakeTestAnswer(diagnosed.nodes.env.allocator,
                                                        ticket->request->slots.Size(), statistics,
                                                        status, diagnostics))) {
                break;
            }

            ++answered;
        }

        return answered;
    }

    Span<const MaterialPlatformColumn> Columns() const noexcept {
        return stats->View().columns;
    }

    const MaterialPlatform& Platform(StringView id) const noexcept {
        const MaterialPlatform* found = FindTestPlatform(*platforms, id);
        CHECK(found != nullptr);
        return *found;
    }

    DiagnosisBench diagnosed;
    SharedPtr<const MaterialPlatforms> platforms;
    MaterialPlatformChoice choice;
    Array<AssetId> derived{diagnosed.nodes.env.allocator};
    shader::DevelopmentShaderStatisticsTable table;
    UniquePtr<MaterialPlatformStats> stats;
    uint64 revision = 1;
    uint64 document = 1;
    uint64 now = MaterialPlatformStats::RestartIntervalNanoseconds;
    bool ok = false;
};

} // namespace material_platform_test

#endif // ROCKS_WITH_EDITOR_DATA
