#include <WorldTestFixtures/CheatFixture.h>

#include <string.h>
#include <WorldTestFixtures/CheatFixture.generated.h>

// 치트 집합 시험 fixture의 치트 본문이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.7절).
// 모든 치트가 같은 기록에 부른 이름·인스턴스 마커·인자를 남긴다.
namespace rocks::world_fixture {

namespace {

CheatRecord record;
CheatHook hookFunction = nullptr;
void* hookUser = nullptr;

// text 앞 63 byte를 NUL로 끝나게 담는다.
template <usize Size>
void CopyText(char (&out)[Size], StringView text) noexcept {
    const usize count = text.ByteCount() < Size - 1 ? text.ByteCount() : Size - 1;
    memcpy(out, text.Data(), count);
    out[count] = '\0';
}

void Note(const CheatSet& self, const char* name, char instance) noexcept {
    ++record.calls;
    record.last = name;
    record.instance = instance;
    record.world = self.GetWorld();
}

} // namespace

CheatRecord& LastCheat() noexcept {
    return record;
}

void ResetCheatRecord() noexcept {
    record = CheatRecord{};
    hookFunction = nullptr;
    hookUser = nullptr;
}

void SetCheatHook(CheatHook hook, void* user) noexcept {
    hookFunction = hook;
    hookUser = user;
}

void CheatBase::Ping() noexcept {
    Note(*this, "Ping", Tag());
}

void CheatAlpha::SetAll(bool flag, int8 i8, int16 i16, int32 i32, int64 i64, uint8 u8, uint16 u16,
                        uint32 u32, uint64 u64, float f32, double f64, Name named,
                        const Text& localized, Guid guid, CheatTeam team,
                        const String& text) noexcept {
    Note(*this, "SetAll", Tag());
    record.flag = flag;
    record.i8 = i8;
    record.i16 = i16;
    record.i32 = i32;
    record.i64 = i64;
    record.u8 = u8;
    record.u16 = u16;
    record.u32 = u32;
    record.u64 = u64;
    record.f32 = f32;
    record.f64 = f64;
    record.named = named;
    CopyText(record.localized, localized.SourcePattern());
    record.guid = guid;
    record.team = team;
    CopyText(record.text, text.View());
}

void CheatAlpha::SetExtra(AssetId asset, ClassRef<CheatSet> type, StringView word) noexcept {
    Note(*this, "SetExtra", Tag());
    record.asset = asset;
    record.classType = type.Id();
    CopyText(record.word, word);
}

void CheatAlpha::Warp(const CheatSpot& spot, int32 times) noexcept {
    Note(*this, "Warp", Tag());
    record.spot = spot;
    record.i32 = times;
}

Result<void> CheatAlpha::Check(int32 count) noexcept {
    Note(*this, "Check", Tag());
    record.i32 = count;
    return count < 0 ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

void CheatAlpha::Grant(int32 amount) noexcept {
    Note(*this, "Grant", Tag());
    record.i32 = amount;
    record.caller = Caller();
}

void CheatAlpha::Say(const String& text) noexcept {
    Note(*this, "Say", Tag());
    CopyText(record.text, text.View());
    static_cast<void>(Print(text.View()));
}

void CheatAlphaTwo::Ping() noexcept {
    // 재정의가 불렸음을 이름으로 남긴다(기반 치트의 invoke가 가상 호출이다).
    Note(*this, "Ping2", Tag());
}

void CheatAlphaTwo::AIDebug() noexcept {
    Note(*this, "AIDebug", Tag());
}

void CheatBravo::AiDebug() noexcept {
    Note(*this, "AiDebug", Tag());
}

void CheatBravo::Sum(int32 a0, int32 a1, int32 a2, int32 a3, int32 a4, int32 a5, int32 a6, int32 a7,
                     int32 a8, int32 a9, int32 a10, int32 a11, int32 a12, int32 a13, int32 a14,
                     int32 a15) noexcept {
    Note(*this, "Sum", Tag());
    record.sum =
        a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + a9 + a10 + a11 + a12 + a13 + a14 + a15;
}

void CheatBravo::Label(const CheatNote& note) noexcept {
    Note(*this, "Label", Tag());
    CopyText(record.label, note.label.View());
    record.labelCount = note.count;
}

void CheatBravo::Hook() noexcept {
    Note(*this, "Hook", Tag());
    if (hookFunction != nullptr) {
        hookFunction(hookUser);
    }
}

} // namespace rocks::world_fixture
