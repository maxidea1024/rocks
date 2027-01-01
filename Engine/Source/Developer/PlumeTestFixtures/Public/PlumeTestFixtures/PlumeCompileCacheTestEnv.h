#pragma once

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompiledFormat.h>
#include <PlumeCompiler/PlumeCachedCompile.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

#include <stdio.h>

// PU4e4b 캐시 시험 장면이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4b): 이미터 A의 입자 생성·갱신이 Gravity 호출을, 갱신이 Drag 호출을 더 부른다(두 즉시
// 상수 Constants.A.Gravity.Accel·Constants.A.Drag.Accel — float, 기본값 SystemAccelDefault).
namespace rocks::plume_compiler_test {

inline constexpr StringView CacheGravity = "Constants.A.Gravity.Accel";
inline constexpr StringView CacheDrag = "Constants.A.Drag.Accel";
// 시험 캐시 예산이다(시험 원소 여럿이 들어간다).
inline constexpr usize CacheBudget = 1u << 20;

struct CacheScene {
    // first·second는 두 호출 이름이다(즉시 상수 Constants.A.<이름>.Accel).
    explicit CacheScene(StringView first = "Gravity", StringView second = "Drag") noexcept
        : accel(env), emitterA(env), system(env) {
        SystemAccelModule(accel, "float", "Particles.Age");
        scripts.Add(CallScriptId(1), accel);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        ScriptDoc& doc = emitterA.doc;
        const Guid gravity = ModuleCall(doc, first, CallScriptId(1));
        const Guid drag = ModuleCall(doc, second, CallScriptId(1));
        doc.Connect(emitterA.map, "Output", gravity, "Source");
        doc.Connect(gravity, "Dest", emitterA.particleSpawn, "Source");
        doc.Connect(gravity, "Dest", drag, "Source");
        doc.Connect(drag, "Dest", emitterA.particleUpdate, "Source");
        system.scripts = &scripts;
        emitters[0] = emitterA.Entry(0, SystemEmitterA);
    }

    PlumeSystemCompileRequest Request(Span<const PlumeCompileConstant> values,
                                      bool rapid = true) noexcept {
        system.rapidIteration = rapid;
        system.rapidIterationValues = values;
        return system.Request(env, emitters);
    }

    ScriptEnv env;
    ScriptDoc accel;
    ScriptLibrary scripts;
    SystemEmitterDoc emitterA;
    SystemDoc system;
    PlumeSystemCompileEmitter emitters[1];
};

inline PlumeCachedCompile CacheRun(const PlumeSystemCompileRequest& request,
                                   PlumeCompileCache& cache) noexcept {
    auto compiled = CompilePlumeSystemCached(request, cache);
    Need(static_cast<bool>(compiled), "CompilePlumeSystemCached failed");
    return Move(compiled.Value());
}

// 캐시 없이 컴파일해 쓴 형식 byte다(실패 컴파일이면 빈 배열).
inline Array<uint8> CacheFresh(const PlumeSystemCompileRequest& request) noexcept {
    auto compiled = CompilePlumeSystem(request);
    Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
    Array<uint8> bytes(TestAllocator());
    if (compiled.Value().succeeded) {
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes)),
             "WritePlumeCompiledSystemData failed");
    }

    return bytes;
}

inline bool CacheSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 두 목록이 같은가. 다르면 첫 차이(개수, 또는 그 자리의 code·subject)를 찍는다(시험 실패의 원인).
inline bool CacheSameMessages(const Array<PlumeCompileMessage>& left,
                              const Array<PlumeCompileMessage>& right) noexcept {
    const auto report = [&](usize index) noexcept {
        printf("CacheSameMessages: %zu vs %zu messages, first difference at %zu\n", left.Size(),
               right.Size(), index);
        for (const Array<PlumeCompileMessage>* list : {&left, &right}) {
            if (index < list->Size()) {
                const PlumeCompileMessage& message = (*list)[index];
                printf("  code %u role %u subject '%.*s' detail '%.*s'\n",
                       static_cast<uint32>(message.code), static_cast<uint32>(message.role),
                       static_cast<int>(message.subject.View().ByteCount()),
                       message.subject.View().Data(),
                       static_cast<int>(message.detail.View().ByteCount()),
                       message.detail.View().Data());
            }
        }
    };

    for (usize index = 0; index < left.Size() || index < right.Size(); ++index) {
        if (index >= left.Size() || index >= right.Size()) {
            report(index);
            return false;
        }

        const PlumeCompileMessage& a = left[index];
        const PlumeCompileMessage& b = right[index];
        if (a.severity != b.severity || a.code != b.code || a.subject.View() != b.subject.View() ||
            !(a.node == b.node) || a.pin != b.pin || a.line != b.line || a.column != b.column ||
            !(a.emitter == b.emitter) || a.role != b.role ||
            a.callPath.Size() != b.callPath.Size() || a.detail.View() != b.detail.View() ||
            a.suggestion.View() != b.suggestion.View()) {
            report(index);
            return false;
        }

        for (usize step = 0; step < a.callPath.Size(); ++step) {
            if (!(a.callPath[step] == b.callPath[step])) {
                report(index);
                return false;
            }
        }
    }

    return true;
}

inline bool CacheHas(const Array<PlumeCompileMessage>& messages, PlumeCompileMessageCode code,
                     StringView subject) noexcept {
    for (const PlumeCompileMessage& message : messages) {
        if (message.code == code && message.subject.View() == subject) {
            return true;
        }
    }

    return false;
}

// 형식 byte를 읽어 즉시 상수 name의 값 byte를 돌려준다(없으면 빈 배열).
inline Array<uint8> CacheLiveValue(Span<const uint8> format, StringView name) noexcept {
    PlumeCompiledSystemData data;
    Need(static_cast<bool>(ReadPlumeCompiledSystemData(format, data)),
         "ReadPlumeCompiledSystemData failed");
    Array<uint8> value(TestAllocator());
    for (const PlumeLiveConstant& constant : data.liveConstants) {
        if (constant.name.View() == name) {
            Need(static_cast<bool>(value.TryAppend(constant.value.View())), "copy failed");
        }
    }

    return value;
}

// 형식 byte에서 kind 구역의 시작 자리다.
inline usize CacheSectionAt(Span<const uint8> format, PlumeCompiledSection kind) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(format, sections)), "frame read failed");
    const Span<const uint8> section = sections.Get(kind);
    Need(!section.IsEmpty(), "section is missing");
    return static_cast<usize>(section.Data() - format.Data());
}

// 형식 byte의 from 자리부터 text가 처음 나오는 자리다(없으면 Need 실패).
inline usize CacheFind(Span<const uint8> format, StringView text, usize from = 0) noexcept {
    for (usize start = from; start + text.ByteCount() <= format.Size(); ++start) {
        bool same = true;
        for (usize index = 0; index < text.ByteCount() && same; ++index) {
            same = format[start + index] == static_cast<uint8>(text.Data()[index]);
        }

        if (same) {
            return start;
        }
    }

    Need(false, "text is not in the format");
    return 0;
}

// 형식 byte에서 LiveConstants 구역 첫 원소의 타입 이름 첫 byte 자리다.
inline usize CacheFirstTypeNameAt(Span<const uint8> format) noexcept {
    const usize start = CacheSectionAt(format, PlumeCompiledSection::LiveConstants);
    const Span<const uint8> section(format.Data() + start, format.Size() - start);
    // 수 → 이름 길이 → 이름(4 정렬) → 타입 이름 길이 → 타입 이름(칸은 uint32, 이름 길이는 2 byte면
    // 충분하다).
    constexpr usize word = sizeof(uint32);
    const usize nameLength =
        static_cast<usize>(section[word]) | static_cast<usize>(section[word + 1]) << 8;
    const usize paddedName = (nameLength + word - 1) / word * word;
    return start + word + word + paddedName + word;
}

} // namespace rocks::plume_compiler_test
