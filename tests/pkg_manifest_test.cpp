#include "vyx/sema/module_resolver.hpp"
#include "vyx/support/package.hpp"
#include "vyx/vm/bundle.hpp"

#include "test_util.hpp"

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace fs = std::filesystem;

using namespace vyx;

namespace {

#ifdef _WIN32
#include <direct.h>
#define VYX_CHDIR _chdir
#else
#include <unistd.h>
#define VYX_CHDIR chdir
#endif

struct Fixture {
    Fixture() {
        static int counter = 0;
        dir_ = fs::temp_directory_path() / ("vyx_pkg_test_" + std::to_string(++counter));
        std::error_code ec;
        fs::remove_all(dir_, ec);
        fs::create_directories(dir_, ec);
        originalCwd_ = fs::current_path(ec);
        VYX_CHDIR(dir_.string().c_str());
    }

    ~Fixture() {
        std::error_code ec;
        VYX_CHDIR(originalCwd_.string().c_str());
        fs::remove_all(dir_, ec);
    }

    fs::path write(const std::string& relative, const std::string& contents) {
        const fs::path path = dir_ / relative;
        fs::create_directories(path.parent_path(), ec_);
        std::ofstream out(path, std::ios::binary);
        out << contents;
        return path;
    }

    const fs::path& directory() const { return dir_; }

private:
    fs::path dir_;
    fs::path originalCwd_;
    std::error_code ec_;
};

using ManifestPtr = std::optional<PackageManifest>;

ManifestPtr parse(const std::string& source) { return parseVyxPkg(source, "vyx.pkg"); }

void testManifestComputedFields() {
    const ManifestPtr manifest =
        parse("let major = \"1\";\n"
              "let minor = \"2\";\n"
              "let name = \"mylib\";\n"
              "let version = major + \".\" + minor;\n"
              "let deps = { \"dep\": \"1.\" + minor };\n"
              "let sources = [\"src\"];\n"
              "fn onResolve(n: string, v: string): string { return v; }\n");

    testutil::check(manifest.has_value(), "computed manifest parses");
    if (!manifest) return;
    testutil::check(manifest->name == "mylib", "computed name");
    testutil::check(manifest->version == "1.2",
                    "computed version concat: " + manifest->version);
    const auto depIt = manifest->dependencies.find("dep");
    testutil::check(depIt != manifest->dependencies.end() && depIt->second == "1.2",
                    "computed dep value: " + (depIt != manifest->dependencies.end()
                                                  ? depIt->second
                                                  : std::string("<missing>")));
    testutil::check(manifest->sourcePaths.size() == 1 && manifest->sourcePaths[0] == "src",
                    "computed sources array");
    testutil::check(manifest->onResolve.has_value() && *manifest->onResolve == "onResolve",
                    "onResolve function detected");
}

void testManifestLiteralRegression() {
    const ManifestPtr manifest =
        parse("let name = \"gfx_lib\"\n"
              "let version = \"0.0.1\"\n"
              "let deps = {}\n"
              "let sources = [\"src\"]\n");

    testutil::check(manifest.has_value(), "literal manifest parses");
    if (!manifest) return;
    testutil::check(manifest->name == "gfx_lib", "literal name");
    testutil::check(manifest->version == "0.0.1", "literal version");
    testutil::check(manifest->dependencies.empty(), "literal empty deps");
    testutil::check(manifest->sourcePaths.size() == 1 && manifest->sourcePaths[0] == "src",
                    "literal sources");
}

void testOnResolveReject() {
    Fixture fixture;
    fixture.write("guard/1.0.0/vyx.pkg",
                  "let name = \"guard\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = {}\n"
                  "let sources = [\"src\"]\n"
                  "fn onResolve(n: string, v: string): bool { return false; }\n");
    fixture.write("guard/1.0.0/src/guard.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("app/vyx.pkg",
                  "let name = \"app\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"guard\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n");
    fixture.write("app/src/app.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("main.vyx", "import \"app\";\nprint(answer());\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(fixture.directory().string());
    std::string error;
    vm::BytecodeModule module =
        resolver.loadProgram((fixture.directory() / "main.vyx").string(), error);

    testutil::check(module.functions.empty(), "rejected dependency fails to resolve");
    testutil::check(error.find("rejected") != std::string::npos,
                    "rejection reports via onResolve: " + error);
}

void testOnResolvePin() {
    Fixture fixture;
    fixture.write("pinned/1.0.0/vyx.pkg",
                  "let name = \"pinned\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"missing\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n"
                  "fn onResolve(n: string, v: string): string { return \"2.0.0\"; }\n");
    fixture.write("pinned/1.0.0/src/pinned.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("pinned/2.0.0/vyx.pkg",
                  "let name = \"pinned\"\n"
                  "let version = \"2.0.0\"\n"
                  "let deps = {}\n"
                  "let sources = [\"src\"]\n");
    fixture.write("pinned/2.0.0/src/pinned.vyx", "fn answer() : i32 { return 2; }\n");
    fixture.write("app/vyx.pkg",
                  "let name = \"app\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"pinned\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n");
    fixture.write("app/src/app.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("main.vyx", "import \"app\";\nprint(answer());\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(fixture.directory().string());
    std::string error;
    vm::BytecodeModule module =
        resolver.loadProgram((fixture.directory() / "main.vyx").string(), error);

    testutil::check(!module.functions.empty() && error.empty(),
                    "onResolve pins dependency to available version: " + error);
}

void testOnBuildReject() {
    Fixture fixture;
    fixture.write("badbuild/1.0.0/vyx.pkg",
                  "let name = \"badbuild\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = {}\n"
                  "let sources = [\"src\"]\n"
                  "fn onBuild(pkg: string, version: string): bool { return false; }\n");
    fixture.write("badbuild/1.0.0/src/badbuild.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("app/vyx.pkg",
                  "let name = \"app\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"badbuild\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n");
    fixture.write("app/src/app.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("main.vyx", "import \"app\";\nprint(answer());\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(fixture.directory().string());
    std::string error;
    vm::BytecodeModule module =
        resolver.loadProgram((fixture.directory() / "main.vyx").string(), error);

    testutil::check(module.functions.empty(), "rejected by onBuild fails to resolve");
    testutil::check(error.find("onBuild") != std::string::npos,
                    "onBuild rejection reported: " + error);
}

void testOnCacheOptOut() {
    Fixture fixture;
    fixture.write("cacheopt/1.0.0/vyx.pkg",
                  "let name = \"cacheopt\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = {}\n"
                  "let sources = [\"src\"]\n"
                  "fn onCache(key: string, pkg: string): bool { return false; }\n");
    fixture.write("cacheopt/1.0.0/src/cacheopt.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("app/vyx.pkg",
                  "let name = \"app\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"cacheopt\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n");
    fixture.write("app/src/app.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("main.vyx", "import \"app\";\nprint(answer());\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(fixture.directory().string());
    std::string error;
    vm::BytecodeModule module =
        resolver.loadProgram((fixture.directory() / "main.vyx").string(), error);

    testutil::check(!module.functions.empty() && error.empty(),
                    "onCache opt-out still resolves: " + error);
    std::string hash = pkgHash("cacheopt", "1.0.0", {});
    testutil::check(!pkgInStore(hash),
                    "onCache false keeps package out of store");
}

void testOnResolveKeepStillFails() {
    Fixture fixture;
    fixture.write("pinned/1.0.0/vyx.pkg",
                  "let name = \"pinned\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"missing\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n"
                  "fn onResolve(n: string, v: string): string { return \"1.0.0\"; }\n");
    fixture.write("pinned/1.0.0/src/pinned.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("app/vyx.pkg",
                  "let name = \"app\"\n"
                  "let version = \"1.0.0\"\n"
                  "let deps = { \"pinned\": \"1.0.0\" }\n"
                  "let sources = [\"src\"]\n");
    fixture.write("app/src/app.vyx", "fn answer() : i32 { return 1; }\n");
    fixture.write("main.vyx", "import \"app\";\nprint(answer());\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(fixture.directory().string());
    std::string error;
    vm::BytecodeModule module =
        resolver.loadProgram((fixture.directory() / "main.vyx").string(), error);

    testutil::check(module.functions.empty(),
                    "onResolve keeping an unsatisfiable version still fails");
    testutil::check(error.find("not found") != std::string::npos,
                    "missing transitive dependency reported: " + error);
}

}  // namespace

void runPkgManifestTests() {
    testManifestComputedFields();
    testManifestLiteralRegression();
    testOnResolveReject();
    testOnResolvePin();
    testOnResolveKeepStillFails();
    testOnBuildReject();
    testOnCacheOptOut();
}