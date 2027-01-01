// Settings > Build: build names, worktree folders, row order, the chosen row and "newer".
#include "build_list.hpp"

#include <cstdio>

namespace {

using namespace build_list;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

const std::wstring root = L"C:\\dev\\gta6master-vodka";

std::wstring build(const wchar_t* checkout) { return build_select::build_in(checkout); }

}  // namespace

int main() {
    expect(name_of(build(root.c_str()), root) == L"main", "the main checkout's build is main");
    expect(name_of(build(root.c_str()), L"c:/DEV/gta6master-vodka/") == L"main",
        "case and a trailing slash do not matter");
    expect(name_of(build(L"C:\\dev\\wt-Bret"), root) == L"wt-Bret", "a worktree build is named by its folder");
    expect(name_of(L"C:/dev/wt-a/build/ci/bin/Release/gta6master.dll", root) == L"wt-a", "forward slashes work");
    expect(name_of(L"D:\\other\\gta6master.dll", root) == L"D:\\other\\gta6master.dll",
        "any other file is shown in full");

    expect(worktree_of("C:/dev/wt-a/.git\n") == "C:\\dev\\wt-a", "the worktree holds the .git file");
    expect(worktree_of("../../../../wt-a/.git\r\n") == "..\\..\\..\\..\\wt-a", "a relative path stays relative");
    expect(worktree_of("").empty(), "an empty file names nothing");

    const std::vector<std::wstring> worktrees{L"C:\\dev\\wt-c", L"C:\\dev\\wt-A", L"C:\\dev\\wt-b"};
    {
        const auto list = rows(root, worktrees, L"");
        expect(list.size() == 4, "one row per checkout");
        expect(list[0].main && list[0].name == L"main" && list[0].file == build(root.c_str()), "main comes first");
        expect(list[1].name == L"wt-A" && list[2].name == L"wt-b" && list[3].name == L"wt-c",
            "worktrees follow by name");
        expect(chosen_row(list, L"") == 0, "no Build setting chooses main");
        expect(chosen_row(list, build(root.c_str())) == 0, "main's own path chooses main");
    }
    {
        const auto list = rows(root, worktrees, L"c:/dev/wt-b/build/ci/bin/release/gta6master.dll");
        expect(list.size() == 4, "a listed choice adds no row");
        expect(chosen_row(list, L"c:/dev/wt-b/build/ci/bin/release/gta6master.dll") == 2, "the choice is found");
    }
    {
        const std::wstring other = L"D:\\other\\gta6master.dll";
        const auto list = rows(root, worktrees, other);
        expect(list.size() == 5 && list[4].name == other && !list[4].main, "another file gets its own row");
        expect(chosen_row(list, other) == 4, "and is the chosen one");
    }
    {
        const auto list = rows(L"", {}, L"");
        expect(list.empty() && chosen_row(list, L"") == -1, "nothing set up gives no rows");
    }

    expect(is_newer(2, 1), "a later build file is newer");
    expect(!is_newer(1, 1) && !is_newer(1, 2), "the same or an earlier file is not");
    expect(!is_newer(0, 1) && !is_newer(1, 0), "an unreadable time is never newer");

    if (failures == 0) std::printf("build_list: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
