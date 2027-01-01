#pragma once

#include "PlumeArrayPortElement.h"
#include "PlumeArrayPortNames.h"
#include "PlumeLog.h"

#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeArrayPortValues.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>

// 배열 포트 실행 객체·인스턴스 데이터·VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.2·9.13.3절 — UE NiagaraDataInterfaceArrayImpl.h). 원소 타입마다
// 템플릿 하나를 쓴다(Position·Vector는 같은 Vec3 판). 헤더에 모두 두어 시험이 실패 할당자로 직접
// 만들 수 있다(모듈 밖 링크 없음).
namespace rocks::detail {

template <typename T>
class PlumeArrayPortRuntime;

// 인스턴스 데이터다(근원마다 — 9.13.3절). 0으로 채운 블록에 InitInstance가 만들고 DestroyInstance가
// 소멸한다(Array가 있어 trivially copyable이 아니다). solo 이동은 블록을 옮기는데(9.10.2절) 자기
// 가리킴이 없어 그대로 성립한다.
// - runtime: 결합 userData는 하나라 VM 함수가 실행 객체 배열·한도를 여기서 읽는다.
// - instance: 경고 글의 시스템 이름(SystemName — 쓸 때마다 읽는다).
// - modified: values가 스크립트 수정 사본인가(아니면 실행 객체 배열을 읽는다 — UE FReadArrayRef).
// - reportedNegativeSize: 음수 크기 Warning을 이 초기화에서 냈는가(PUD287).
template <typename T>
struct PlumeArrayPortInstance {
    explicit PlumeArrayPortInstance(Allocator& allocator) noexcept : values(allocator) {
    }

    const PlumeArrayPortRuntime<T>* runtime = nullptr;
    const PlumeSystemInstance* instance = nullptr;
    bool modified = false;
    bool reportedNegativeSize = false;
    Array<T> values;
};

// 원소 타입을 지운 읽기 자리다(PlumeReadArrayPortValues — 근원 objectType이 배열 class임을 본
// 뒤에만 이 기반으로 본다).
class PlumeArrayPortRuntimeBase : public PlumePortRuntime {
public:
    // data(이 실행 객체로 초기화한 인스턴스 데이터 또는 null)의 읽기 배열이다(수정 사본이 있으면
    // 그것, 아니면 실행 객체 배열).
    virtual PlumeArrayPortValues Values(const void* data) const noexcept = 0;
};

template <typename T>
class PlumeArrayPortRuntime final : public PlumeArrayPortRuntimeBase {
public:
    using Element = PlumeArrayElement<T>;
    using Instance = PlumeArrayPortInstance<T>;

    // values는 포트 객체 값의 사본이다. allocator는 인스턴스 수정 사본을 잡는다(모듈 기본 — 시험은
    // 실패 할당자). typeName은 경고 글의 class 이름(정적 글), atomics는 Int32 원자 함수 셋이
    // 있는가. syncCpuToGpu는 gpuSyncMode가 SyncCpuToGpu·SyncBoth인가(GPU에 수정 사본을 보냄 —
    // 08.30.2절, UE bShouldSyncToGpu).
    PlumeArrayPortRuntime(Allocator& allocator, Array<T> values, int32 maxElements,
                          StringView typeName, bool atomics, bool syncCpuToGpu) noexcept
        : allocator_(&allocator), values_(Move(values)), maxElements_(maxElements),
          typeName_(typeName), atomics_(atomics), syncCpuToGpu_(syncCpuToGpu) {
    }

    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override {
        Instance* state = ConstructAt<Instance>(data, *allocator_);
        state->runtime = this;
        state->instance = context.instance;
        return Result<void>::Success();
    }

    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override {
        (void)context;
        DestroyAt(static_cast<Instance*>(data));
    }

    // 함수 이름·판 1·specifier 없음·성분 수가 서명과 같을 때만 결합한다(9.13.2절). 아니면 NotFound.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        using BindResult = Result<PlumeVmBoundExternal>;
        if (data == nullptr || info.functionVersion != plume_array_port::FunctionVersion ||
            !info.specifiers.IsEmpty()) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        for (const Shape& shape : Shapes) {
            if (shape.atomic && !atomics_) {
                continue;
            }

            if (info.function == shape.name && info.inputCount == shape.inputs &&
                info.outputCount == shape.outputs) {
                return BindResult::Success(PlumeVmBoundExternal{shape.function, data});
            }
        }

        return BindResult::Failure(ErrorCode::NotFound);
    }

    PlumeArrayPortValues Values(const void* data) const noexcept override {
        const Instance* state = static_cast<const Instance*>(data);
        const Array<T>& values = state != nullptr && state->modified ? state->values : values_;
        return PlumeArrayPortValues{values.Data(), values.Size()};
    }

    // GPU 포트 word 둘(Docs/Design/Plume/08-Simulation/08.30-Pu9g3ArrayPortsGpuRead.ko.md
    // 8.30.2절): 원소 수 N, 첫 원소의 data 번호. 원소 N개와 원소 기본값 하나의 bit(원소마다 C개)를
    // data 끝에 더한다. 읽는 배열은 syncCpuToGpu면 읽기 배열(수정 사본이 있으면 그것), 아니면 실행
    // 객체 배열이다. 오류: InvalidArgument(instanceData null·words 길이가 2가 아님·data 번호나
    // 끝이 uint32 밖 — Error 로그), OutOfMemory.
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override {
        if (instanceData == nullptr) {
            Log::Error(LogPlume, "Plume array port {Class} has no instance data for GPU words",
                       typeName_);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (words.Size() != plume_array_port::GpuWords) {
            Log::Error(LogPlume,
                       "Plume array port {Class} got {Count} GPU words instead of {Words}",
                       typeName_, words.Size(), plume_array_port::GpuWords);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Instance& state = *static_cast<const Instance*>(instanceData);
        const Array<T>& values = syncCpuToGpu_ ? Readable(state) : values_;
        // 원소 N개와 기본값 하나다. 시작과 끝이 uint32 안이어야 한다(N의 int32 범위도 덮음).
        const usize start = data.Size();
        const usize limit = NumericLimits<uint32>::Max();
        if (start > limit || values.Size() >= limit / C ||
            (values.Size() + 1) * C > limit - start) {
            Log::Error(LogPlume, "Plume array port {Class} GPU data is too large", typeName_);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!data.TryReserve(start + (values.Size() + 1) * C)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 여유를 잡았으므로 더하기는 실패하지 않는다.
        uint32 bits[C] = {};
        for (usize index = 0; index <= values.Size(); ++index) {
            Element::GpuBits(index < values.Size() ? values[index] : Element::Default(), bits);
            for (uint32 component = 0; component < C; ++component) {
                if (!data.TryPushBack(bits[component])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        words[0] = static_cast<uint32>(static_cast<int32>(values.Size()));
        words[1] = static_cast<uint32>(start);
        return Result<void>::Success();
    }

    // 실행 객체 배열이다(읽기 배열 — 수정 사본이 없을 때).
    const Array<T>& RuntimeValues() const noexcept {
        return values_;
    }

    int32 MaxElements() const noexcept {
        return maxElements_;
    }

    StringView TypeName() const noexcept {
        return typeName_;
    }

private:
    static constexpr uint32 C = Element::Components;

    struct Shape {
        StringView name;
        uint32 inputs;
        uint32 outputs;
        PlumeVmExternalFunction function;
        bool atomic;
    };

    static Instance& StateOf(const PlumeVmExternalContext& context) noexcept {
        return *static_cast<Instance*>(context.UserData());
    }

    // 지금 읽는 배열이다(수정 사본 또는 실행 객체 배열).
    static const Array<T>& Readable(const Instance& state) noexcept {
        return state.modified ? state.values : state.runtime->values_;
    }

    // 쓸 배열이다. 처음 쓰기면 실행 객체 배열을 사본으로 복사한다(UE FWriteArrayRef). 할당 실패는
    // OutOfMemory다(그 실행이 오류로 끝난다 — 7장).
    static ErrorCode Writable(Instance& state, Array<T>*& out) noexcept {
        if (!state.modified) {
            const Array<T>& source = state.runtime->values_;
            state.values.Clear();
            if (auto appended = state.values.TryAppend(source.View()); !appended) {
                return ErrorCode::OutOfMemory;
            }

            state.modified = true;
        }

        out = &state.values;
        return ErrorCode::None;
    }

    static bool ValidIndex(const Array<T>& values, int32 index) noexcept {
        return index >= 0 && static_cast<usize>(index) < values.Size();
    }

    static int32 Count(const Array<T>& values) noexcept {
        return static_cast<int32>(values.Size());
    }

    static ErrorCode LengthRows(const PlumeVmExternalContext& context) noexcept {
        const int32 count = Count(Readable(StateOf(context)));
        for (int32 row = 0; row < context.RowCount(); ++row) {
            context.SetOutputInt(0, row, count);
        }

        return ErrorCode::None;
    }

    static ErrorCode IsValidIndexRows(const PlumeVmExternalContext& context) noexcept {
        const Array<T>& values = Readable(StateOf(context));
        for (int32 row = 0; row < context.RowCount(); ++row) {
            const bool valid = ValidIndex(values, context.InputInt(0, row));
            context.SetOutputInt(0, row, valid ? PlumeArrayVmTrue : PlumeArrayVmFalse);
        }

        return ErrorCode::None;
    }

    static ErrorCode LastIndexRows(const PlumeVmExternalContext& context) noexcept {
        const int32 last = Count(Readable(StateOf(context))) - 1;
        for (int32 row = 0; row < context.RowCount(); ++row) {
            context.SetOutputInt(0, row, last);
        }

        return ErrorCode::None;
    }

    // 빈 배열이면 원소 기본값, 아니면 clamp(Index, 0, N - 1)(UE FMath::Clamp).
    static ErrorCode GetRows(const PlumeVmExternalContext& context) noexcept {
        const Array<T>& values = Readable(StateOf(context));
        const int32 count = Count(values);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            if (count == 0) {
                Element::Write(context, 0, row, Element::Default());
                continue;
            }

            int32 index = context.InputInt(0, row);
            index = index < 0 ? 0 : (index > count - 1 ? count - 1 : index);
            Element::Write(context, 0, row, values[static_cast<usize>(index)]);
        }

        return ErrorCode::None;
    }

    static ErrorCode ClearRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        // 복사 없이 빈 사본으로 둔다(같은 결과 — 9.13.3절).
        state.values.Clear();
        state.modified = true;
        return ErrorCode::None;
    }

    // 음수 크기면 근원마다·초기화마다 Warning 한 번이고 바꾸지 않는다(PUD287).
    static bool RejectNegative(Instance& state, StringView function, int32 count) noexcept {
        if (count >= 0) {
            return false;
        }

        if (!state.reportedNegativeSize) {
            state.reportedNegativeSize = true;
            Log::Warning(LogPlume,
                         "Plume port {Class} {Function} of system {System} got a negative size "
                         "{Num}; the call is ignored",
                         state.runtime->typeName_, function, state.instance->SystemName(), count);
        }

        return true;
    }

    // 원소 수를 count로 바꾸고 [from, count)를 fill로 채운다(늘린 원소만 — 줄이면 앞쪽이 남는다).
    static ErrorCode ResizeTo(Array<T>& values, int32 count, const T& fill, bool fillAll) noexcept {
        const usize before = values.Size();
        const usize after = static_cast<usize>(count);
        if (auto resized = values.TryResize(after); !resized) {
            return ErrorCode::OutOfMemory;
        }

        for (usize index = fillAll ? 0 : before; index < after; ++index) {
            values[index] = fill;
        }

        return ErrorCode::None;
    }

    // 첫 행의 입력만 쓴다(UE ensure(NumInstances == 1) — 9.13.2절).
    static ErrorCode ResizeRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        if (context.RowCount() <= 0) {
            return ErrorCode::None;
        }

        const int32 count = context.InputInt(0, 0);
        if (RejectNegative(state, plume_array_port::Resize, count)) {
            return ErrorCode::None;
        }

        Array<T>* values = nullptr;
        if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
            return error;
        }

        return ResizeTo(*values, count, Element::Default(), false);
    }

    static ErrorCode ResizeAndFillRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        if (context.RowCount() <= 0) {
            return ErrorCode::None;
        }

        const int32 count = context.InputInt(0, 0);
        const bool newOnly = context.InputInt(1, 0) != PlumeArrayVmFalse;
        const T fill = Element::Read(context, 2, 0);
        if (RejectNegative(state, plume_array_port::ResizeAndFill, count)) {
            return ErrorCode::None;
        }

        Array<T>* values = nullptr;
        if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
            return error;
        }

        return ResizeTo(*values, count, fill, !newOnly);
    }

    static ErrorCode SetArrayElemRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            if (context.InputInt(0, row) != PlumeArrayVmFalse) {
                continue;
            }

            const int32 index = context.InputInt(1, row);
            if (!ValidIndex(Readable(state), index)) {
                continue;
            }

            Array<T>* values = nullptr;
            if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
                return error;
            }

            (*values)[static_cast<usize>(index)] = Element::Read(context, 2, row);
        }

        return ErrorCode::None;
    }

    static ErrorCode AddRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        const int32 limit = state.runtime->maxElements_;
        const usize maximum =
            limit > 0 ? static_cast<usize>(limit) : static_cast<usize>(NumericLimits<int32>::Max());
        for (int32 row = 0; row < context.RowCount(); ++row) {
            if (context.InputInt(0, row) != PlumeArrayVmFalse ||
                Readable(state).Size() >= maximum) {
                continue;
            }

            Array<T>* values = nullptr;
            if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
                return error;
            }

            if (auto pushed = values->TryPushBack(Element::Read(context, 1, row)); !pushed) {
                return ErrorCode::OutOfMemory;
            }
        }

        return ErrorCode::None;
    }

    static ErrorCode RemoveLastElemRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            if (context.InputInt(0, row) != PlumeArrayVmFalse || Readable(state).Size() == 0) {
                Element::Write(context, 0, row, Element::Default());
                context.SetOutputInt(C, row, PlumeArrayVmFalse);
                continue;
            }

            Array<T>* values = nullptr;
            if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
                return error;
            }

            const T last = (*values)[values->Size() - 1];
            (void)values->TryResize(values->Size() - 1); // 줄이기는 실패하지 않는다
            Element::Write(context, 0, row, last);
            context.SetOutputInt(C, row, PlumeArrayVmTrue);
        }

        return ErrorCode::None;
    }

    // 원자 함수 셋의 공통 본문이다(Int32만 — 출력 (이전 값, 새 값), 건너뛰거나 범위 밖이면 (0, 0)).
    template <int32 (*Apply)(int32, int32)>
    static ErrorCode AtomicRows(const PlumeVmExternalContext& context) noexcept {
        if constexpr (!IsSameV<T, int32>) {
            // Int32가 아닌 원소는 Bind가 원자 함수를 결합하지 않는다(atomics 거짓).
            (void)context;
            return ErrorCode::NotFound;
        } else {
            return AtomicIntRows<Apply>(context);
        }
    }

    template <int32 (*Apply)(int32, int32)>
    static ErrorCode AtomicIntRows(const PlumeVmExternalContext& context) noexcept {
        Instance& state = StateOf(context);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            const int32 index = context.InputInt(1, row);
            if (context.InputInt(0, row) != PlumeArrayVmFalse ||
                !ValidIndex(Readable(state), index)) {
                context.SetOutputInt(0, row, 0);
                context.SetOutputInt(1, row, 0);
                continue;
            }

            Array<T>* values = nullptr;
            if (ErrorCode error = Writable(state, values); error != ErrorCode::None) {
                return error;
            }

            int32& slot = (*values)[static_cast<usize>(index)];
            const int32 previous = slot;
            const int32 current = Apply(previous, context.InputInt(2, row));
            slot = current;
            context.SetOutputInt(0, row, previous);
            context.SetOutputInt(1, row, current);
        }

        return ErrorCode::None;
    }

    // UE InterlockedAdd와 같이 uint32로 감긴다(C++ int32 넘침을 두지 않는다).
    static int32 WrappingAdd(int32 left, int32 right) noexcept {
        return static_cast<int32>(static_cast<uint32>(left) + static_cast<uint32>(right));
    }

    static int32 Minimum(int32 left, int32 right) noexcept {
        return left < right ? left : right;
    }

    static int32 Maximum(int32 left, int32 right) noexcept {
        return left > right ? left : right;
    }

    static ErrorCode AtomicAddRows(const PlumeVmExternalContext& context) noexcept {
        return AtomicRows<&WrappingAdd>(context);
    }

    static ErrorCode AtomicMinRows(const PlumeVmExternalContext& context) noexcept {
        return AtomicRows<&Minimum>(context);
    }

    static ErrorCode AtomicMaxRows(const PlumeVmExternalContext& context) noexcept {
        return AtomicRows<&Maximum>(context);
    }

    // 성분 수(멤버 핀 제외 — 입력/출력)다(9.13.2절 테이블).
    static constexpr Shape Shapes[] = {
        {plume_array_port::Length, 0, 1, &LengthRows, false},
        {plume_array_port::IsValidIndex, 1, 1, &IsValidIndexRows, false},
        {plume_array_port::LastIndex, 0, 1, &LastIndexRows, false},
        {plume_array_port::Get, 1, C, &GetRows, false},
        {plume_array_port::Clear, 0, 0, &ClearRows, false},
        {plume_array_port::Resize, 1, 0, &ResizeRows, false},
        {plume_array_port::ResizeAndFill, 2 + C, 0, &ResizeAndFillRows, false},
        {plume_array_port::SetArrayElem, 2 + C, 0, &SetArrayElemRows, false},
        {plume_array_port::Add, 1 + C, 0, &AddRows, false},
        {plume_array_port::RemoveLastElem, 1, C + 1, &RemoveLastElemRows, false},
        {plume_array_port::AtomicAdd, 3, 2, &AtomicAddRows, true},
        {plume_array_port::AtomicMin, 3, 2, &AtomicMinRows, true},
        {plume_array_port::AtomicMax, 3, 2, &AtomicMaxRows, true},
    };

    Allocator* allocator_;
    Array<T> values_;
    int32 maxElements_;
    StringView typeName_;
    bool atomics_;
    bool syncCpuToGpu_;
};

} // namespace rocks::detail
