#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCurveUeLuts.h"
#include "PlumeModuleBench.h"

#include <Core/Guid.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/PlumeCurveLutBake.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/Vector2CurvePort.generated.h>
#include <Plume/Vector4CurvePort.generated.h>
#include <Plume/VectorCurvePort.generated.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU8e3 UE 저장 LUT 대조다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.9절·
// 9.11.12절): 엔진 원본을 가져와 생긴 포트 기본값(판 holder 객체)마다 LUT를 구워, 생성 헤더
// PlumeCurveUeLuts.h에 기록한 UE 에디터 패키지 저장 LUT(ShaderLUT·LUT 칸 넷)와 float 비트로
// 비교한다.
namespace rocks::plume_cook_test {

namespace {

// 생성 헤더의 원소 수다(다섯 스크립트의 커브 Input 노드 — 9.11.10절).
constexpr usize UeLutCount = 7;
static_assert(sizeof(CurveUeLuts) / sizeof(CurveUeLuts[0]) == UeLutCount);
// 엔진 원본 경로를 논리 패키지 경로로 바꾸는 머리다.
constexpr StringView UeLutPackageRoot = "/Engine/Plume/";

// record.script의 고정 id 표 줄이다(없으면 null).
const PlumeEngineScriptEntry* UeLutEntry(const PlumeCurveUeLut& record) noexcept {
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        const StringView path = entry.packagePath;
        if (!path.StartsWith(UeLutPackageRoot)) {
            continue;
        }

        auto rest = path.TryMidBytes(UeLutPackageRoot.ByteCount());
        if (rest && rest.Value() == record.script) {
            return &entry;
        }
    }

    return nullptr;
}

// version 테이블에서 node 원소의 포트 객체 handle이다(없으면 null).
ObjectHandle UeLutPort(const PlumeScriptVersion& version, Guid node) noexcept {
    for (usize index = 0; index < version.portDefaults.Size(); ++index) {
        if (version.portDefaults[index].node == node) {
            return version.portDefaults[index].port.Handle();
        }
    }

    return ObjectHandle{};
}

// 포트 객체(class 이름 portClass)를 CurvePortBase로 읽어 fn(port)를 부른다. 모르는 class나 읽기
// 실패는 거짓이다.
template <class Fn>
bool UeLutWithPort(ModuleBench& bench, ObjectHandle handle, StringView portClass,
                   Fn&& fn) noexcept {
    ObjectRegistry& registry = bench.env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    const auto read = [&]<class T>(T*) noexcept {
        auto borrowed = registry.Resolve<T>(access, handle);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return false;
        }

        fn(static_cast<const CurvePortBase&>(*pointer.Value()));
        return true;
    };

    if (portClass == "CurvePort") {
        return read(static_cast<CurvePort*>(nullptr));
    }

    if (portClass == "Vector2CurvePort") {
        return read(static_cast<Vector2CurvePort*>(nullptr));
    }

    if (portClass == "VectorCurvePort") {
        return read(static_cast<VectorCurvePort*>(nullptr));
    }

    if (portClass == "Vector4CurvePort") {
        return read(static_cast<Vector4CurvePort*>(nullptr));
    }

    if (portClass == "ColorCurvePort") {
        return read(static_cast<ColorCurvePort*>(nullptr));
    }

    return false;
}

// value의 IEEE 754 비트다(UE 기록과 비트로 비교).
uint32 UeLutBits(float value) noexcept {
    return plume_compiler_test::FloatBits(value);
}

// 구운 lut가 record와 비트로 같은가. 다르면 첫 차이를 stderr에 찍는다.
bool UeLutSame(const PlumeCurveUeLut& record, const PlumeCurveLut& lut) noexcept {
    const uint32 fields[] = {UeLutBits(lut.minTime), UeLutBits(lut.maxTime),
                             UeLutBits(lut.invTimeRange), UeLutBits(lut.samplesMinusOne)};
    const uint32 expected[] = {record.minTime, record.maxTime, record.invTimeRange,
                               record.samplesMinusOne};
    for (usize index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
        if (fields[index] != expected[index]) {
            fprintf(stderr, "%.*s %.*s: LUT field %u is 0x%08X, UE stored 0x%08X\n",
                    static_cast<int>(record.script.ByteCount()), record.script.Data(),
                    static_cast<int>(record.input.ByteCount()), record.input.Data(),
                    static_cast<uint32>(index), fields[index], expected[index]);
            return false;
        }
    }

    if (lut.values.Size() != record.valueCount) {
        fprintf(stderr, "%.*s %.*s: LUT has %u values, UE stored %u\n",
                static_cast<int>(record.script.ByteCount()), record.script.Data(),
                static_cast<int>(record.input.ByteCount()), record.input.Data(),
                static_cast<uint32>(lut.values.Size()), static_cast<uint32>(record.valueCount));
        return false;
    }

    for (usize index = 0; index < record.valueCount; ++index) {
        if (UeLutBits(lut.values[index]) != record.values[index]) {
            fprintf(stderr, "%.*s %.*s: LUT value %u is 0x%08X, UE stored 0x%08X\n",
                    static_cast<int>(record.script.ByteCount()), record.script.Data(),
                    static_cast<int>(record.input.ByteCount()), record.input.Data(),
                    static_cast<uint32>(index), UeLutBits(lut.values[index]), record.values[index]);
            return false;
        }
    }

    return true;
}

} // namespace

// 원소마다: 고정 id 표의 스크립트를 찾고, 그 판 테이블의 노드 원소가 기록한 class의 객체이며,
// 그 객체를 구운 LUT(UE 5.8 식 — PUD273)가 UE 저장 값과 비트가 같다.
TEST(PlumeCurvePort_UeStoredLuts) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const PlumeCurveUeLut& record : CurveUeLuts) {
        const PlumeEngineScriptEntry* entry = UeLutEntry(record);
        REQUIRE(entry != nullptr);
        auto node = TryParseGuid(record.node);
        REQUIRE(node);
        const ObjectHandle port = UeLutPort(bench.VersionOf(entry->id), node.Value());
        REQUIRE(!port.IsNull());
        bool same = false;
        const bool read =
            UeLutWithPort(bench, port, record.portClass, [&](const CurvePortBase& value) noexcept {
                const TangentCurve* curves[PlumeCurveMaxComponents] = {};
                const uint32 count = value.Curves(curves);
                auto lut = PlumeBakeCurveLut(Span<const TangentCurve* const>(curves, count),
                                             value.LutSettings());
                REQUIRE(lut);
                same = UeLutSame(record, lut.Value());
            });
        CHECK(read);
        CHECK(same);
    }
}

// 엔진 스크립트마다 판 테이블 원소 수가 그 스크립트의 기록 수와 같다 — 커브 Input이 없는
// 스크립트에는 원소가 없고, 합은 기록 수다(9.11.12절 PU8e3 — 다섯 스크립트 1·1·1·2·2).
TEST(PlumeCurvePort_UeStoredLutsCoverPortDefaults) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    usize total = 0;
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        usize records = 0;
        for (const PlumeCurveUeLut& record : CurveUeLuts) {
            records += UeLutEntry(record) == &entry ? 1 : 0;
        }

        const usize defaults = bench.VersionOf(entry.id).portDefaults.Size();
        if (defaults != records) {
            fprintf(stderr, "%.*s: %zu port defaults, %zu UE LUT records\n",
                    static_cast<int>(entry.sourcePath.ByteCount()), entry.sourcePath.Data(),
                    defaults, records);
        }

        CHECK(defaults == records);
        total += defaults;
    }

    CHECK(total == UeLutCount);
}

} // namespace rocks::plume_cook_test

#endif
