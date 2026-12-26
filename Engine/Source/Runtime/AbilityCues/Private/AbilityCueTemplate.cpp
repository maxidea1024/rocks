#include "AbilityCueReader.h"

#include <AbilityCues/AbilityCueTemplate.h>
#include <Core/Move.h>

namespace rocks {

Result<SharedPtr<const AbilityCueTemplate>>
MakeAbilityCueTemplate(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle cue,
                       const tags::TagDictionary& dictionary, Allocator& allocator,
                       Array<AbilityCueIssue>& issues) noexcept {
    using Out = SharedPtr<const AbilityCueTemplate>;
    auto made = SharedPtr<AbilityCueTemplate>::TryMake(allocator, dictionary, allocator);
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    const usize before = issues.Size();
    AbilityCueReader reader(assets, access, dictionary, allocator, issues);
    if (auto read = reader.Read(cue, *made.Value()); !read) {
        return Result<Out>::Failure(read.Error());
    }

    return Result<Out>::Success(issues.Size() == before ? Out(Move(made.Value())) : Out());
}

} // namespace rocks
