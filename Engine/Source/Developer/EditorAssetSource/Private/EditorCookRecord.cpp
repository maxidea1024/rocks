#include "EditorCookRecord.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>

// 원천 기록 정리다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부").
namespace rocks::detail {

namespace {

// entry가 Hard 의존이나 bundle 구성원으로 가리키는 기록 항목의 칸마다 visit(칸)을 부른다(기록에
// 없는 대상은 건너뛴다).
template <class Visit>
void VisitCookRecordTargets(const CookedManifest& record, const CookedManifestEntry& entry,
                            Visit&& visit) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard) {
            continue;
        }

        if (const CookedManifestEntry* target = record.Find(dependency.asset); target != nullptr) {
            visit(static_cast<usize>(target - record.entries.Data()));
        }
    }

    for (const CookedManifestBundle& bundle : entry.bundles) {
        for (const AssetId member : bundle.members) {
            if (const CookedManifestEntry* target = record.Find(member); target != nullptr) {
                visit(static_cast<usize>(target - record.entries.Data()));
            }
        }
    }
}

bool CookRecordKeyLess(const String& left, const String& right) noexcept {
    return StringView::CompareBytes(left.View(), right.View()) < 0;
}

// 경로 키 조립의 인라인 크기다.
inline constexpr usize CookRecordKeyInlineBytes = 256;

// path의 경로 키를 out에 둔다. 규칙 위반 경로는 빈 키다(겹치지 않음). 오류: 할당 실패.
Result<void> CookRecordPathKey(Allocator& allocator, StringView path, String& out) noexcept {
    StringBuilder<CookRecordKeyInlineBytes> key(allocator);
    auto made = TryMakeNamePathKey(path, allocator, key);
    if (!made) {
        return made.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(made.Error())
                                                      : Result<void>::Success();
    }

    return out.TryAssign(key.View());
}

// 항목 from의 깊은 복사본을 out 끝에 더한다(용량은 미리 잡았다).
Result<void> AppendCookRecordEntry(Allocator& allocator, const CookedManifestEntry& from,
                                   CookedManifest& out) noexcept {
    CookedManifestEntry copy(allocator);
    if (auto copied = CopyCookedManifestEntry(from, copy); !copied) {
        return copied;
    }

    return out.entries.TryPushBack(Move(copy));
}

} // namespace

Result<usize> DropCookRecordEntries(CookedManifest& record, Span<uint8> drop,
                                    Array<uint8>& verified) noexcept {
    const usize count = record.entries.Size();
    Allocator& allocator = record.entries.GetAllocator();
    // 역방향 표(CSR): starts[t]..starts[t + 1]이 칸 t를 가리키는 참조자 칸이다.
    Array<usize> starts(allocator);
    Array<usize> referrers(allocator);
    Array<usize> queue(allocator);
    Result<void> step = starts.TryResize(count + 1);
    if (step) {
        step = queue.TryReserve(count);
    }

    if (!step) {
        return Result<usize>::Failure(step.Error());
    }

    for (usize at = 0; at <= count; ++at) {
        starts[at] = 0;
    }

    for (const CookedManifestEntry& entry : record.entries) {
        VisitCookRecordTargets(record, entry,
                               [&starts](usize target) noexcept { ++starts[target + 1]; });
    }

    for (usize at = 0; at < count; ++at) {
        starts[at + 1] += starts[at];
    }

    if (auto sized = referrers.TryResize(starts[count]); !sized) {
        return Result<usize>::Failure(sized.Error());
    }

    Array<usize> filled(allocator);
    if (auto copied = filled.TryAppend(starts.View()); !copied) {
        return Result<usize>::Failure(copied.Error());
    }

    for (usize at = 0; at < count; ++at) {
        VisitCookRecordTargets(
            record, record.entries[at],
            [&referrers, &filled, at](usize target) noexcept { referrers[filled[target]++] = at; });
    }

    // 큐: 빼는 칸에서 참조자로 한 번씩 퍼진다(칸마다 한 번만 넣는다).
    for (usize at = 0; at < count; ++at) {
        if (drop[at] != 0) {
            (void)queue.TryPushBack(at);
        }
    }

    for (usize head = 0; head < queue.Size(); ++head) {
        const usize target = queue[head];
        for (usize edge = starts[target]; edge < starts[target + 1]; ++edge) {
            const usize referrer = referrers[edge];
            if (drop[referrer] == 0) {
                drop[referrer] = 1;
                (void)queue.TryPushBack(referrer);
            }
        }
    }

    const bool marked = !verified.IsEmpty();
    usize kept = 0;
    for (usize at = 0; at < count; ++at) {
        if (drop[at] != 0) {
            continue;
        }

        if (kept != at) {
            record.entries[kept] = Move(record.entries[at]);
            if (marked) {
                verified[kept] = verified[at];
            }
        }

        ++kept;
    }

    const usize removed = count - kept;
    if (removed != 0) {
        // 뒤 꼬리를 지운다(축소라 할당하지 않는다).
        (void)record.entries.TryRemoveAt(kept, removed);
        if (marked) {
            (void)verified.TryRemoveAt(kept, removed);
        }
    }

    // 전체 해시는 남은 항목의 것이다. 어긋나면 기록을 쓰지도 읽지도 못한다.
    record.contentHash = ComputeCookedContentHash(record);
    return Result<usize>::Success(removed);
}

Result<void> AlignCookRecordHeader(CookedManifest& record, const CookedManifest& header) noexcept {
    if (auto assigned = record.profileId.TryAssign(header.profileId.View()); !assigned) {
        return assigned;
    }

    record.profileSettings = header.profileSettings;
    record.cookSettings = header.cookSettings;
    record.engineContentSettings = header.engineContentSettings;
    record.shaderSettings = header.shaderSettings;
    record.cookerVersion = header.cookerVersion;
    record.cookedBy = header.cookedBy;
    Allocator& allocator = record.entries.GetAllocator();
    Array<CookedManifestBackend> backends(allocator);
    if (auto reserved = backends.TryReserve(header.backends.Size()); !reserved) {
        return reserved;
    }

    for (const CookedManifestBackend& source : header.backends) {
        CookedManifestBackend copy(allocator);
        copy.preview = source.preview;
        if (auto assigned = copy.name.TryAssign(source.name.View()); !assigned) {
            return assigned;
        }

        if (auto reserved = copy.formats.TryReserve(source.formats.Size()); !reserved) {
            return reserved;
        }

        for (const String& format : source.formats) {
            String formatCopy(allocator);
            if (auto assigned = formatCopy.TryAssign(format.View()); !assigned) {
                return assigned;
            }

            (void)copy.formats.TryPushBack(Move(formatCopy));
        }

        (void)backends.TryPushBack(Move(copy));
    }

    record.backends = Move(backends);
    return Result<void>::Success();
}

Result<usize> MergeCookRecord(Allocator& allocator, const CookedManifest& record,
                              Span<const uint8> verified, Span<const CookedManifestEntry> cooked,
                              const CookedManifest& header, CookedManifest& out,
                              Array<uint8>& outVerified) noexcept {
    Array<String> cookedKeys(allocator);
    if (auto reserved = cookedKeys.TryReserve(cooked.Size()); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    for (const CookedManifestEntry& entry : cooked) {
        String key(allocator);
        if (auto made = CookRecordPathKey(allocator, entry.pathHint.View(), key); !made) {
            return Result<usize>::Failure(made.Error());
        }

        (void)cookedKeys.TryPushBack(Move(key));
    }

    algo::Sort(cookedKeys.View(), &CookRecordKeyLess);

    const usize upper = record.entries.Size() + cooked.Size();
    Array<uint8> drop(allocator);
    Result<void> step = out.entries.TryReserve(upper);
    if (step) {
        step = outVerified.TryReserve(upper);
    }

    if (step) {
        step = drop.TryReserve(upper);
    }

    if (!step) {
        return Result<usize>::Failure(step.Error());
    }

    // 두 정렬 목록을 id 순으로 합친다(같은 id는 cooked가 이긴다).
    const usize existing = record.entries.Size();
    usize from = 0;
    usize next = 0;
    while (from < existing || next < cooked.Size()) {
        const bool takeCooked =
            next < cooked.Size() && (from == existing || !GuidLess(record.entries[from].asset.value,
                                                                   cooked[next].asset.value));
        if (takeCooked) {
            if (from < existing && record.entries[from].asset == cooked[next].asset) {
                ++from;
            }

            if (auto appended = AppendCookRecordEntry(allocator, cooked[next], out); !appended) {
                return Result<usize>::Failure(appended.Error());
            }

            (void)outVerified.TryPushBack(1);
            (void)drop.TryPushBack(0);
            ++next;
            continue;
        }

        const CookedManifestEntry& kept = record.entries[from];
        if (auto appended = AppendCookRecordEntry(allocator, kept, out); !appended) {
            return Result<usize>::Failure(appended.Error());
        }

        String key(allocator);
        if (auto made = CookRecordPathKey(allocator, kept.pathHint.View(), key); !made) {
            return Result<usize>::Failure(made.Error());
        }

        uint8 collides = 0;
        if (!key.IsEmpty()) {
            const usize found = algo::LowerBound(cookedKeys.View(), key, &CookRecordKeyLess);
            collides = found < cookedKeys.Size() && cookedKeys[found].View() == key.View() ? 1 : 0;
        }

        (void)outVerified.TryPushBack(verified.IsEmpty() ? uint8{0} : verified[from]);
        (void)drop.TryPushBack(collides);
        ++from;
    }

    auto removed = DropCookRecordEntries(out, drop.View(), outVerified);
    if (!removed) {
        return removed;
    }

    if (auto aligned = AlignCookRecordHeader(out, header); !aligned) {
        return Result<usize>::Failure(aligned.Error());
    }

    return removed;
}

} // namespace rocks::detail
