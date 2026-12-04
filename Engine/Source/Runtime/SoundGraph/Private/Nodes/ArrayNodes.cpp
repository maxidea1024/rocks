#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/Memory.h>

// 배열 노드 묶음이다(Docs/Design/AudioSystem 3.57.29절, UE MetasoundArrayNodes·ArrayRandomNode·
// ArrayShuffleNode). 설정 ints[0]은 배열 핀 타입이다. 배열을 만드는 노드(Set·Concatenate·Subset)는
// 상태 버퍼(MaxSoundGraphArray 원소)를 가리키는 view를 낸다 — 무할당(UE는 trigger마다 할당하고 길이
// 상한이 없다, 07장). 원소 표현은 칸 표현과 같아 원소 byte를 그대로 출력 칸에 쓴다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr int32 NoArrayIndex = -1;
constexpr int32 DefaultNoRepeats = 1;
// 반복 금지 창 상한(Num/2 — MaxSoundGraphArray/2)이다.
constexpr uint32 MaxArrayHistory = MaxSoundGraphArray / 2;
// Shuffle trigger 입력 수(Reset Seed·Shuffle·Next)와 "없음" 표지다.
constexpr uint32 ShuffleTriggerInputs = 3;
constexpr uint32 NoShuffleInput = ShuffleTriggerInputs;

SoundPinType ArrayTypeSetting(const SoundNodeSettings& settings) noexcept {
    return static_cast<SoundPinType>(settings.ints[0]);
}

usize ArrayElementSize(SoundPinType arrayType) noexcept {
    return SoundArrayElementBytes(SoundArrayElementType(arrayType));
}

const uint8* ArrayElementAt(const SoundArrayView& view, usize elementBytes, uint32 index) noexcept {
    return static_cast<const uint8*>(view.data) + static_cast<usize>(index) * elementBytes;
}

// 원소 하나를 담는 칸 크기 값이다(최대 8 byte — Time·주소).
struct ArrayElementValue {
    uint64 bits = 0;

    void Load(const uint8* from, usize bytes) noexcept {
        bits = 0;
        platform::MemoryCopy(&bits, from, bytes);
    }

    void Store(void* to, usize bytes) const noexcept {
        platform::MemoryCopy(to, &bits, bytes);
    }
};

// 배열 상태 버퍼다(원소 MaxSoundGraphArray개 — 8 byte 정렬).
struct ArrayBuffer {
    uint32 count = 0;
    uint64 storage[MaxSoundGraphArray] = {};

    uint8* Bytes() noexcept {
        return reinterpret_cast<uint8*>(storage);
    }

    SoundArrayView View() const noexcept {
        return SoundArrayView{storage, count};
    }

    // view 원소를 끝에 붙인다(상한에서 자른다).
    void Append(const SoundArrayView& view, usize elementBytes) noexcept {
        const uint32 room = MaxSoundGraphArray - count;
        const uint32 taken = view.count < room ? view.count : room;
        if (taken != 0) {
            platform::MemoryCopy(Bytes() + static_cast<usize>(count) * elementBytes, view.data,
                                 static_cast<usize>(taken) * elementBytes);
        }

        count += taken;
    }
};

Result<void> CheckArrayType(const SoundNodeSettings& settings) noexcept {
    return IsSoundArrayType(ArrayTypeSetting(settings))
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

usize NoArrayState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoArrayInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

template <class State>
usize ArrayStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(State);
}

template <class State>
void ArrayStateInit(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<State>(state);
}

// --- Num·Get Last Index(블록마다) ---

Result<void> DescribeArrayNum(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    layout.AddInput("Array", ArrayTypeSetting(settings));
    layout.AddOutput("Num", SoundPinType::Int);
    return Result<void>::Success();
}

void ExecuteArrayNum(void*, const SoundNodeContext& context) noexcept {
    context.IntOut(0) = static_cast<int32>(context.ArrayIn(0).count);
}

Result<void> DescribeArrayLastIndex(const SoundNodeSettings& settings,
                                    SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    layout.AddInput("Array", ArrayTypeSetting(settings));
    layout.AddOutput("Last Index", SoundPinType::Int);
    return Result<void>::Success();
}

void ExecuteArrayLastIndex(void*, const SoundNodeContext& context) noexcept {
    context.IntOut(0) = static_cast<int32>(context.ArrayIn(0).count) - 1;
}

// --- Get(trigger가 있는 블록에 한 번, 번호 밖이면 그대로) ---

struct ArrayGetState {
    ArrayElementValue value;
    bool started = false;
};

Result<void> DescribeArrayGet(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Array", arrayType);
    layout.AddInput("Index", SoundPinType::Int, SoundValue::Int(0));
    layout.AddOutput("Element", SoundArrayElementType(arrayType));
    return Result<void>::Success();
}

void ExecuteArrayGet(void* state, const SoundNodeContext& context) noexcept {
    ArrayGetState& get = *static_cast<ArrayGetState*>(state);
    const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
    const SoundArrayView& array = context.ArrayIn(1);
    const int32 index = context.IntIn(2);
    const bool valid = index >= 0 && static_cast<uint32>(index) < array.count;
    // 생성·Reset 때는 trigger 없이 번호가 맞으면 복사한다(UE 생성자·Reset).
    if ((!get.started || context.TriggerIn(0).IsTriggered()) && valid) {
        get.value.Load(ArrayElementAt(array, bytes, static_cast<uint32>(index)), bytes);
    }

    get.started = true;
    get.value.Store(context.outputs[0], bytes);
}

// --- Set(자기 사본 — 첫 블록·Reset 때 Init Array에서, trigger마다 제자리 쓰기) ---

struct ArraySetState {
    ArrayBuffer buffer;
    bool started = false;
};

Result<void> DescribeArraySet(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Init Array", arrayType);
    layout.AddInput("Index", SoundPinType::Int, SoundValue::Int(0));
    layout.AddInput("Value", SoundArrayElementType(arrayType));
    layout.AddOutput("Array", arrayType);
    return Result<void>::Success();
}

void ExecuteArraySet(void* state, const SoundNodeContext& context) noexcept {
    ArraySetState& set = *static_cast<ArraySetState*>(state);
    const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
    if (!set.started) {
        set.started = true;
        set.buffer.count = 0;
        set.buffer.Append(context.ArrayIn(1), bytes);
    }

    const int32 index = context.IntIn(2);
    if (context.TriggerIn(0).IsTriggered() && index >= 0 &&
        static_cast<uint32>(index) < set.buffer.count) {
        platform::MemoryCopy(set.buffer.Bytes() + static_cast<usize>(index) * bytes,
                             context.inputs[3], bytes);
    }

    context.ArrayOut(0) = set.buffer.View();
}

// --- Concatenate(trigger 때 Left + Right, 상한에서 자른다) ---

Result<void> DescribeArrayConcatenate(const SoundNodeSettings& settings,
                                      SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Left Array", arrayType);
    layout.AddInput("Right Array", arrayType);
    layout.AddOutput("Array", arrayType);
    return Result<void>::Success();
}

void ExecuteArrayConcatenate(void* state, const SoundNodeContext& context) noexcept {
    ArrayBuffer& buffer = *static_cast<ArrayBuffer*>(state);
    if (context.TriggerIn(0).IsTriggered()) {
        const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
        buffer.count = 0;
        buffer.Append(context.ArrayIn(1), bytes);
        buffer.Append(context.ArrayIn(2), bytes);
    }

    context.ArrayOut(0) = buffer.View();
}

// --- Subset(trigger 때 양 끝 포함, 범위는 자른다) ---

Result<void> DescribeArraySubset(const SoundNodeSettings& settings,
                                 SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Array", arrayType);
    layout.AddInput("Start Index", SoundPinType::Int, SoundValue::Int(0));
    layout.AddInput("End Index", SoundPinType::Int, SoundValue::Int(0));
    // 문서 핀 키는 노드 안에서 유일하다(UE는 입출력 모두 "Array").
    layout.AddOutput("Out Array", arrayType);
    return Result<void>::Success();
}

void ExecuteArraySubset(void* state, const SoundNodeContext& context) noexcept {
    ArrayBuffer& buffer = *static_cast<ArrayBuffer*>(state);
    if (context.TriggerIn(0).IsTriggered()) {
        const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
        const SoundArrayView& array = context.ArrayIn(1);
        const int64 start = context.IntIn(2) > 0 ? context.IntIn(2) : 0;
        const int64 last = static_cast<int64>(context.IntIn(3)) + 1;
        const int64 end = last < static_cast<int64>(array.count) ? last : array.count;
        buffer.count = 0;
        if (start < end) {
            buffer.Append(SoundArrayView{ArrayElementAt(array, bytes, static_cast<uint32>(start)),
                                         static_cast<uint32>(end - start)},
                          bytes);
        }
    }

    context.ArrayOut(0) = buffer.View();
}

// 두 trigger 입력을 frame 순서로 처리한다(같은 frame은 first 먼저 — UE는 종류별로 모아 처리해 블록
// 안 순서가 바뀐다, 07장).
template <class First, class Second>
void MergeTriggers(const TriggerBuffer& first, const TriggerBuffer& second, First&& onFirst,
                   Second&& onSecond) noexcept {
    uint32 a = 0;
    uint32 b = 0;
    while (a < first.count || b < second.count) {
        if (b >= second.count || (a < first.count && first.frames[a] <= second.frames[b])) {
            onFirst(static_cast<uint32>(first.frames[a++]));
        } else {
            onSecond(static_cast<uint32>(second.frames[b++]));
        }
    }
}

// --- Random Get(가중치·반복 금지 창) ---

struct ArrayRandomState {
    ArrayRandomState(uint64 seed, uint32 node) noexcept
        : stream(seed, SoundNodeRandomStream(node)), instanceSeed(seed), node(node) {
    }

    RandomStream stream;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    SoundSeedTracker tracker;
    ArrayElementValue value;
    int32 index = NoArrayIndex;
    // 반복 금지 창(최근 고른 번호 — 고리)이다.
    uint16 history[MaxArrayHistory] = {};
    uint32 historyCount = 0;
    uint32 historyHead = 0;
    uint32 order = 0;
};

Result<void> DescribeArrayRandomGet(const SoundNodeSettings& settings,
                                    SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Next", SoundPinType::Trigger);
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddInput("In Array", arrayType);
    layout.AddInput("Weights", SoundPinType::FloatArray);
    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    layout.AddInput("No Repeats", SoundPinType::Int, SoundValue::Int(DefaultNoRepeats));
    layout.AddOutput("On Next", SoundPinType::Trigger);
    layout.AddOutput("On Reset", SoundPinType::Trigger);
    layout.AddOutput("Value", SoundArrayElementType(arrayType));
    layout.AddOutput("Index", SoundPinType::Int);
    return Result<void>::Success();
}

void InitArrayRandomGet(void* state, const SoundNodeSettings&,
                        const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<ArrayRandomState>(state, environment.seed, environment.node);
}

bool InRandomHistory(const ArrayRandomState& random, uint32 index) noexcept {
    for (uint32 at = 0; at < random.historyCount; ++at) {
        if (random.history[at] == index) {
            return true;
        }
    }

    return false;
}

// 반복 금지 창 길이다(UE: Num ≤ 2면 0, −1이면 Num/2, 아니면 [0, Num/2]).
uint32 RandomHistoryOrder(int32 noRepeats, uint32 count) noexcept {
    if (count <= 2) {
        return 0;
    }

    const uint32 half = count / 2;
    if (noRepeats == NoArrayIndex) {
        return half;
    }

    return noRepeats <= 0 ? 0 : (static_cast<uint32>(noRepeats) < half ? noRepeats : half);
}

// 다음 번호를 고른다(UE FArrayRandomGet::NextValue — 가중치 Weights[i mod W], 음수는 0).
uint32 NextRandomArrayIndex(ArrayRandomState& random, uint32 count, const SoundArrayView& weights,
                            int32 noRepeats) noexcept {
    const uint32 order = RandomHistoryOrder(noRepeats, count);
    if (order != random.order) {
        random.order = order;
        random.historyCount = 0;
        random.historyHead = 0;
    }

    const float* weight = weights.Elements<float>();
    const auto weightOf = [&](uint32 index) noexcept {
        if (weights.count == 0) {
            return 1.0;
        }

        const float value = weight[index % weights.count];
        return value > 0.0f ? static_cast<double>(value) : 0.0;
    };

    const auto total = [&](bool uniform) noexcept {
        double sum = 0.0;
        for (uint32 index = 0; index < count; ++index) {
            sum += InRandomHistory(random, index) ? 0.0 : (uniform ? 1.0 : weightOf(index));
        }

        return sum;
    };

    double sum = total(false);
    if (sum <= 0.0 && random.historyCount != 0) {
        random.historyCount = 0;
        random.historyHead = 0;
        sum = total(false);
    }

    const bool uniform = sum <= 0.0;
    sum = uniform ? total(true) : sum;
    const double choice = static_cast<double>(random.stream.NextFloat01()) * sum;
    double cumulative = 0.0;
    uint32 chosen = 0;
    for (uint32 index = 0; index < count; ++index) {
        if (InRandomHistory(random, index)) {
            continue;
        }

        chosen = index;
        cumulative += uniform ? 1.0 : weightOf(index);
        if (cumulative > choice) {
            break;
        }
    }

    if (random.order != 0) {
        if (random.historyCount < random.order) {
            random.history[random.historyCount++] = static_cast<uint16>(chosen);
        } else {
            random.history[random.historyHead] = static_cast<uint16>(chosen);
            random.historyHead = (random.historyHead + 1) % random.order;
        }
    }

    return chosen;
}

void ExecuteArrayRandomGet(void* state, const SoundNodeContext& context) noexcept {
    ArrayRandomState& random = *static_cast<ArrayRandomState*>(state);
    const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
    const SoundArrayView& array = context.ArrayIn(2);
    const int32 seed = context.IntIn(4);
    TriggerBuffer& onNext = context.TriggerOut(0);
    TriggerBuffer& onReset = context.TriggerOut(1);
    onNext.Clear();
    onReset.Clear();
    MergeTriggers(
        context.TriggerIn(1), context.TriggerIn(0),
        [&](uint32 frame) noexcept {
            random.tracker.Evaluate(seed, random.stream, random.instanceSeed, random.node);
            random.stream.Reset();
            onReset.Add(frame);
        },
        [&](uint32 frame) noexcept {
            onNext.Add(frame);
            if (array.count == 0) {
                return;
            }

            random.tracker.Evaluate(seed, random.stream, random.instanceSeed, random.node);
            const uint32 chosen =
                NextRandomArrayIndex(random, array.count, context.ArrayIn(3), context.IntIn(5));
            random.index = static_cast<int32>(chosen);
            random.value.Load(ArrayElementAt(array, bytes, chosen % array.count), bytes);
        });
    random.value.Store(context.outputs[2], bytes);
    context.IntOut(3) = random.index;
}

// --- Shuffle(Fisher–Yates, 끝에서 Auto Shuffle) ---

struct ArrayShuffleState {
    ArrayShuffleState(uint64 seed, uint32 node) noexcept
        : stream(seed, SoundNodeRandomStream(node)), instanceSeed(seed), node(node) {
    }

    RandomStream stream;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    SoundSeedTracker tracker;
    ArrayElementValue value;
    uint16 indices[MaxSoundGraphArray] = {};
    uint32 size = 0;
    uint32 current = 0;
    int32 previous = NoArrayIndex;
    bool built = false;
};

Result<void> DescribeArrayShuffle(const SoundNodeSettings& settings,
                                  SoundNodeLayout& layout) noexcept {
    if (auto checked = CheckArrayType(settings); !checked) {
        return checked;
    }

    const SoundPinType arrayType = ArrayTypeSetting(settings);
    layout.AddInput("Next", SoundPinType::Trigger);
    layout.AddInput("Shuffle", SoundPinType::Trigger);
    layout.AddInput("Reset Seed", SoundPinType::Trigger);
    layout.AddInput("In Array", arrayType);
    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    layout.AddInput("Auto Shuffle", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddOutput("On Next", SoundPinType::Trigger);
    layout.AddOutput("On Shuffle", SoundPinType::Trigger);
    layout.AddOutput("On Reset Seed", SoundPinType::Trigger);
    layout.AddOutput("Value", SoundArrayElementType(arrayType));
    return Result<void>::Success();
}

void InitArrayShuffle(void* state, const SoundNodeSettings&,
                      const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<ArrayShuffleState>(state, environment.seed, environment.node);
}

// 섞는다(Fisher–Yates). 섞은 첫 번호가 직전 값이면 1..N−1 중 하나와 바꾼다(UE).
void ShuffleArrayIndices(ArrayShuffleState& shuffle) noexcept {
    for (uint32 at = shuffle.size; at > 1; --at) {
        const auto other =
            static_cast<uint32>(shuffle.stream.NextInt32InRange(0, static_cast<int32>(at) - 1));
        const uint16 kept = shuffle.indices[at - 1];
        shuffle.indices[at - 1] = shuffle.indices[other];
        shuffle.indices[other] = kept;
    }

    if (shuffle.size > 1 && static_cast<int32>(shuffle.indices[0]) == shuffle.previous) {
        const auto other = static_cast<uint32>(
            shuffle.stream.NextInt32InRange(1, static_cast<int32>(shuffle.size) - 1));
        const uint16 kept = shuffle.indices[0];
        shuffle.indices[0] = shuffle.indices[other];
        shuffle.indices[other] = kept;
    }

    shuffle.current = 0;
}

void ExecuteArrayShuffle(void* state, const SoundNodeContext& context) noexcept {
    ArrayShuffleState& shuffle = *static_cast<ArrayShuffleState*>(state);
    const usize bytes = ArrayElementSize(ArrayTypeSetting(*context.settings));
    const SoundArrayView& array = context.ArrayIn(3);
    const int32 seed = context.IntIn(4);
    const bool autoShuffle = context.BoolIn(5);
    const uint32 count = array.count < MaxSoundGraphArray ? array.count : MaxSoundGraphArray;
    // On Next·On Reset Seed는 입력 trigger 그대로다(UE — 빈 배열에서도).
    context.TriggerOut(0) = context.TriggerIn(0);
    context.TriggerOut(2) = context.TriggerIn(2);
    TriggerBuffer& onShuffle = context.TriggerOut(1);
    onShuffle.Clear();
    if (count != 0) {
        shuffle.tracker.Evaluate(seed, shuffle.stream, shuffle.instanceSeed, shuffle.node);
        // 크기 변화는 다시 만든다(첫 섞기는 On Shuffle 없음 — UE).
        if (!shuffle.built || shuffle.size != count) {
            shuffle.built = true;
            shuffle.size = count;
            for (uint32 index = 0; index < count; ++index) {
                shuffle.indices[index] = static_cast<uint16>(index);
            }

            ShuffleArrayIndices(shuffle);
        }

        const auto next = [&](uint32 frame) noexcept {
            if (shuffle.current >= shuffle.size) {
                if (autoShuffle) {
                    ShuffleArrayIndices(shuffle);
                    onShuffle.Add(frame);
                } else {
                    shuffle.current = 0;
                }
            }

            const uint32 chosen = shuffle.indices[shuffle.current++];
            shuffle.previous = static_cast<int32>(chosen);
            shuffle.value.Load(ArrayElementAt(array, bytes, chosen % array.count), bytes);
        };

        // frame 순서로, 같은 frame은 Reset Seed·Shuffle·Next 순이다(UE 처리 순).
        const TriggerBuffer* inputs[] = {&context.TriggerIn(2), &context.TriggerIn(1),
                                         &context.TriggerIn(0)};
        uint32 at[] = {0, 0, 0};
        for (;;) {
            uint32 pick = NoShuffleInput;
            for (uint32 input = 0; input < ShuffleTriggerInputs; ++input) {
                if (at[input] < inputs[input]->count &&
                    (pick == NoShuffleInput ||
                     inputs[input]->frames[at[input]] < inputs[pick]->frames[at[pick]])) {
                    pick = input;
                }
            }

            if (pick == NoShuffleInput) {
                break;
            }

            const uint32 frame = inputs[pick]->frames[at[pick]++];
            if (pick == 0) {
                shuffle.stream.Reset();
            } else if (pick == 1) {
                ShuffleArrayIndices(shuffle);
                onShuffle.Add(frame);
            } else {
                next(frame);
            }
        }
    }

    shuffle.value.Store(context.outputs[3], bytes);
}

} // namespace

const SoundNodeType ArrayNumNode{
    "Sound.ArrayNum", 1, &DescribeArrayNum, &NoArrayState, &NoArrayInit, &ExecuteArrayNum};
const SoundNodeType ArrayLastIndexNode{
    "Sound.ArrayLastIndex", 1, &DescribeArrayLastIndex, &NoArrayState, &NoArrayInit,
    &ExecuteArrayLastIndex};
const SoundNodeType ArrayGetNode{"Sound.ArrayGet",
                                 1,
                                 &DescribeArrayGet,
                                 &ArrayStateBytes<ArrayGetState>,
                                 &ArrayStateInit<ArrayGetState>,
                                 &ExecuteArrayGet};
const SoundNodeType ArraySetNode{"Sound.ArraySet",
                                 1,
                                 &DescribeArraySet,
                                 &ArrayStateBytes<ArraySetState>,
                                 &ArrayStateInit<ArraySetState>,
                                 &ExecuteArraySet};
const SoundNodeType ArrayConcatenateNode{
    "Sound.ArrayConcatenate",     1,
    &DescribeArrayConcatenate,    &ArrayStateBytes<ArrayBuffer>,
    &ArrayStateInit<ArrayBuffer>, &ExecuteArrayConcatenate};
const SoundNodeType ArraySubsetNode{"Sound.ArraySubset",          1,
                                    &DescribeArraySubset,         &ArrayStateBytes<ArrayBuffer>,
                                    &ArrayStateInit<ArrayBuffer>, &ExecuteArraySubset};
const SoundNodeType ArrayRandomGetNode{"Sound.ArrayRandomGet",  1,
                                       &DescribeArrayRandomGet, &ArrayStateBytes<ArrayRandomState>,
                                       &InitArrayRandomGet,     &ExecuteArrayRandomGet};
const SoundNodeType ArrayShuffleNode{"Sound.ArrayShuffle",  1,
                                     &DescribeArrayShuffle, &ArrayStateBytes<ArrayShuffleState>,
                                     &InitArrayShuffle,     &ExecuteArrayShuffle};

} // namespace rocks::soundgraph::nodes
