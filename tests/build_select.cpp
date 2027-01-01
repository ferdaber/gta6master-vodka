// Which build the loader loads and how it names its copy of that build.
#include "build_select.hpp"

#include <cstdio>

namespace {

using namespace build_select;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

}  // namespace

int main() {
    const std::wstring built = L"C:\\trainer\\build\\ci\\bin\\Release\\gta6master.dll";
    expect(build_in(L"C:\\trainer") == built, "the Release build of a checkout");
    expect(build_in(L"C:\\trainer\\") == built, "a trailing backslash on the root is ignored");
    expect(build_in(L"C:\\trainer//\\") == built, "trailing slashes on the root are ignored");
    expect(build_in(L"").empty(), "no root, no build");
    expect(build_in(L"\\").empty(), "a root of slashes only is no root");

    expect(choose(L"F:\\forced.dll", L"C:\\chosen.dll", L"C:\\trainer") == L"F:\\forced.dll", "forced beats chosen");
    expect(choose(L"", L"C:\\chosen.dll", L"C:\\trainer") == L"C:\\chosen.dll", "chosen beats root");
    expect(choose(L"", L"", L"C:\\trainer") == built, "the root is the fallback");
    expect(choose(L"", L"", L"").empty(), "nothing set up");

    const auto name = copy_name(1234, 98765432100ULL);
    expect(name == L"gta6master.loaded-1234-98765432100.dll", "the copy's name");
    expect(is_copy_name(name), "its own names are copies");
    expect(!is_copy_name(L"gta6master.dll"), "the build file is not a copy");
    expect(!is_copy_name(L"gta6master-loader.dll"), "the loader is not a copy");
    expect(!is_copy_name(L"gta6master.loaded-.dll"), "the bare prefix and suffix are not a copy");
    expect(!is_copy_name(L"gta6master.loaded-"), "the bare prefix is not a copy");
    expect(!is_copy_name(L"gta6master.loaded-1-2.pdb"), "another suffix is not a copy");

    expect(folder_of(L"C:\\a\\b.dll") == L"C:\\a", "the folder of a Windows path");
    expect(folder_of(L"C:/a/b.dll") == L"C:/a", "forward slashes work");
    expect(folder_of(L"b.dll").empty(), "a bare name has no folder");

    expect(is_full_path(L"C:\\a\\b.dll"), "a drive path");
    expect(is_full_path(L"d:/a/b.dll"), "a drive path with forward slashes");
    expect(is_full_path(L"\\\\server\\share\\b.dll"), "a UNC path");
    expect(!is_full_path(L""), "an empty path");
    expect(!is_full_path(L"b.dll"), "a bare name");
    expect(!is_full_path(L"build\\b.dll"), "a relative path");
    expect(!is_full_path(L"C:b.dll"), "a path relative to a drive's folder");
    expect(!is_full_path(L"\\a\\b.dll"), "a path relative to the drive");
    expect(!is_full_path(L"\\\\"), "slashes without a server");
    expect(!is_full_path(L"1:\\b.dll"), "a digit is no drive letter");

    if (failures == 0) std::printf("build_select: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
