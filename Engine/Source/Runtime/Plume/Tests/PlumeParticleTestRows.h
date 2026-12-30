#pragma once

#include <Base/Compiler.h>

#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeDataSetLayout.h>

// Plume 렌더러 시험(PU7b Ribbon 정점 자료·PU7c 리더·Light 모으기 — Docs/Design/Plume/10-Renderers/
// 10.15·10.16절)이 함께 쓰는 데이터셋 행 만들기다. 변수를 더하고 Begin → 값 쓰기 → Finish 순으로
// 버퍼를 만든다.
namespace rocks::plume_particle_rows_test {

struct ParticleRows {
    // 변수를 더한다(Begin 전).
    void Add(StringView name, PlumeTypeId type) noexcept {
        ready = ready && static_cast<bool>(layout.AddVariable(name, type));
    }

    // rows행 쓰기를 연다.
    void Begin(int32 rows) noexcept {
        count = rows;
        ready = ready && static_cast<bool>(set.Init(layout)) &&
                static_cast<bool>(set.BeginSimulate()) && static_cast<bool>(set.Allocate(rows));
        open = ready;
    }

    // float 변수 name의 component 열에 values를 쓴다.
    void Floats(StringView name, uint32 component, Span<const float> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        float* column = set.DestinationData()->FloatComponent(variable.floatStart + component);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = values[row];
        }
    }

    // half 변수 name의 component 열에 values를 binary16으로 쓴다.
    void Halves(StringView name, uint32 component, Span<const float> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        uint16* column = set.DestinationData()->HalfComponent(variable.halfStart + component);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = platform::PlatformMath::FloatToHalf(values[row]);
        }
    }

    // int·bool·id 변수 name의 component 열에 values를 쓴다.
    void Ints(StringView name, uint32 component, Span<const int32> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        int32* column = set.DestinationData()->Int32Component(variable.int32Start + component);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = values[row];
        }
    }

    // 3성분 float 변수 name(position·vec3) 행들을 쓴다.
    void Vec3s(StringView name, Span<const Vec3> points) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, points.Size(), variable)) {
            return;
        }

        ParticleBuffer& buffer = *set.DestinationData();
        for (usize row = 0; row < points.Size(); ++row) {
            buffer.FloatComponent(variable.floatStart)[row] = points[row].x;
            buffer.FloatComponent(variable.floatStart + 1)[row] = points[row].y;
            buffer.FloatComponent(variable.floatStart + 2)[row] = points[row].z;
        }
    }

    // 쓰기를 닫는다.
    void Finish() noexcept {
        if (open) {
            set.SetDestinationCount(count);
            set.EndSimulate();
            open = false;
        }
    }

    const ParticleBuffer* Buffer() const noexcept {
        return set.CurrentData();
    }

    PlumeDataSetLayout layout;
    ParticleSet set;
    int32 count = 0;
    bool ready = true;
    bool open = false;

private:
    // 변수 name의 서술을 variable에 둔다(없거나 쓰는 중이 아니면 ready 거짓과 거짓).
    bool Variable(StringView name, usize rows, PlumeDataSetVariable& variable) noexcept {
        auto found = layout.FindVariable(name);
        if (!open || !found || rows != static_cast<usize>(count)) {
            ready = false;
            return false;
        }

        variable = layout.Variable(found.Value());
        return true;
    }
};

} // namespace rocks::plume_particle_rows_test
