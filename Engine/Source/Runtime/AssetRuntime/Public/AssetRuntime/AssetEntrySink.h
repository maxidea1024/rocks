#pragma once

#include <AssetRuntime/AssetLoader.h>

// AssetManager가 패키지 준비자에게 내놓는 항목 표 창이다(Docs/Design/AssetSystem 22.4절 2 —
// SP-AS5).
namespace rocks {

// 준비자(AssetPackagePreparer::Pump)가 끝난 준비의 항목을 AssetManager 표로 넘길 때 쓰는 창이다.
// 준비자는 로더를 직접 만지지 않는다. Pump 안에서만 쓴다(Game 스레드 — 밖에서 부르면 계약 위반이라
// platform::Fatal이다. 포인터를 쥐어 두었다가 Tick·다른 스레드에서 쓰지 않는다). AssetManager가
// 만들고 소유한다.
class AssetEntrySink {
public:
    // 항목을 덧붙이거나 덮고 remove id 칸을 빈 칸으로 만든다(로더·AssetManager 표 한 묶음 — 22.4절
    // 1의 AssetManager 순서와 같다). 오류·판정 순서는 AssetLoader::PrepareAddEntries와 같다(문맥
    // 오류는 없다 — 준비자 Pump 안이다). 실패하면 아무것도 바뀌지 않는다. failure가 있으면 진단을
    // 적는다.
    //
    // 예:
    //   if (auto added = sink.AddEntries(batch.View(), stale.View(), &diagnostic); !added) {
    //       /* 그 준비는 added.Error()로 Failed */
    //   }
    virtual Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                                    AssetDiagnostic* failure) noexcept = 0;

    // 로더 EntryReplaceState와 같다(Free·Held·Draining — 22.4절 1).
    virtual AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept = 0;

    // 그 id 칸의 지금 항목이다(없거나 빈 칸이면 null — 같은 항목 판정·Warning에 쓴다). 다음
    // AddEntries 전까지 유효하다.
    virtual const CookedManifestEntry* FindEntry(AssetId asset) const noexcept = 0;

    // 경로 키(대소문자 무시)를 쥔 id다(없으면 null id — 지운 에셋·옮긴 경로의 낡은 항목 찾기).
    virtual AssetId FindEntryByPathKey(StringView path) const noexcept = 0;

protected:
    ~AssetEntrySink() = default;
};

} // namespace rocks
